#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "touchpad.h"

namespace {
constexpr USHORT kDigitizerPage = 0x0D;
constexpr USHORT kTouchPadUsage = 0x05;
constexpr USHORT kGenericDesktopPage = 0x01;
constexpr USHORT kUsageX = 0x30;
constexpr USHORT kUsageY = 0x31;
constexpr USHORT kUsageTip = 0x42;
constexpr USHORT kUsageContactId = 0x51;
constexpr USHORT kUsageContactCount = 0x54;

std::wstring ReadRawDeviceName(HANDLE device) {
    UINT size = 0;
    if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, nullptr, &size) != 0 || size == 0) return {};
    std::wstring name(size, L'\0');
    if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, name.data(), &size) == static_cast<UINT>(-1)) return {};
    if (!name.empty() && name.back() == L'\0') name.pop_back();
    return name;
}

bool QueryProduct(HANDLE device, std::wstring& product) {
    wchar_t buffer[512]{};
    if (HidD_GetProductString(device, buffer, sizeof(buffer))) {
        product = buffer;
        return !product.empty();
    }
    return false;
}

HANDLE OpenHidForQuery(const std::wstring& path) {
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        handle = CreateFileW(path.c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    if (handle == INVALID_HANDLE_VALUE) {
        handle = CreateFileW(path.c_str(), 0,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    return handle;
}
}

Touchpad::~Touchpad() {
    Shutdown();
}

std::vector<TouchpadDeviceInfo> Touchpad::EnumerateDevices() {
    std::vector<TouchpadDeviceInfo> result;
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || count == 0) return result;
    std::vector<RAWINPUTDEVICELIST> list(count);
    count = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
    if (count == static_cast<UINT>(-1)) return result;

    for (UINT i = 0; i < count; ++i) {
        if (list[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT size = sizeof(info);
        if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size) == static_cast<UINT>(-1)) continue;
        if (info.dwType != RIM_TYPEHID) continue;
        if (info.hid.usUsagePage != kDigitizerPage || info.hid.usUsage != kTouchPadUsage) continue;

        TouchpadDeviceInfo device;
        device.deviceName = ReadRawDeviceName(list[i].hDevice);
        device.usagePage = info.hid.usUsagePage;
        device.usage = info.hid.usUsage;
        device.rawHandle = list[i].hDevice;
        HANDLE handle = OpenHidForQuery(device.deviceName);
        if (handle != INVALID_HANDLE_VALUE) {
            QueryProduct(handle, device.product);
            PHIDP_PREPARSED_DATA preparsed = nullptr;
            if (HidD_GetPreparsedData(handle, &preparsed) && preparsed) {
                HIDP_CAPS caps{};
                if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
                    device.inputReportLength = caps.InputReportByteLength;
                    device.valueCaps = caps.NumberInputValueCaps;
                }
                HidD_FreePreparsedData(preparsed);
            }
            CloseHandle(handle);
        }
        result.push_back(std::move(device));
    }
    return result;
}

bool Touchpad::Initialize(std::wstring* error) {
    Shutdown();
    devices_ = EnumerateDevices();
    if (devices_.empty()) {
        if (error) *error = L"未检测到精确式触控板。请确认设备支持 Windows Precision Touchpad。";
        return false;
    }

    std::wstring lastError = L"触控板打开失败";
    for (auto& device : devices_) {
        if (OpenDevice(device.deviceName, &lastError)) {
            device.selected = true;
            rawDevice_ = device.rawHandle;
            deviceName_ = device.deviceName;
            product_ = device.product.empty() ? L"精确式触控板" : device.product;
            return true;
        }
    }
    if (error) *error = lastError;
    return false;
}

bool Touchpad::OpenDevice(const std::wstring& path, std::wstring* error) {
    HANDLE handle = OpenHidForQuery(path);
    if (handle == INVALID_HANDLE_VALUE) {
        if (error) *error = L"无法打开触控板设备：" + FormatError(GetLastError());
        return false;
    }
    PHIDP_PREPARSED_DATA preparsed = nullptr;
    if (!HidD_GetPreparsedData(handle, &preparsed) || !preparsed) {
        if (error) *error = L"无法读取触控板 HID 描述：" + FormatError(GetLastError());
        CloseHandle(handle);
        return false;
    }
    HIDP_CAPS caps{};
    if (HidP_GetCaps(preparsed, &caps) != HIDP_STATUS_SUCCESS) {
        if (error) *error = L"触控板 HID 能力查询失败。";
        HidD_FreePreparsedData(preparsed);
        CloseHandle(handle);
        return false;
    }

    deviceHandle_ = handle;
    preparsed_ = preparsed;
    inputReportLength_ = caps.InputReportByteLength;
    xRange_ = QueryRange(kDigitizerPage, kUsageX);
    yRange_ = QueryRange(kDigitizerPage, kUsageY);
    if (!xRange_.known) xRange_ = QueryRange(kGenericDesktopPage, kUsageX);
    if (!yRange_.known) yRange_ = QueryRange(kGenericDesktopPage, kUsageY);
    tipValueLocation_ = ResolveValueLocation(kDigitizerPage, kUsageTip);
    contactIdLocation_ = ResolveValueLocation(kDigitizerPage, kUsageContactId);
    contactCountLocation_ = ResolveValueLocation(kDigitizerPage, kUsageContactCount);
    xLocation_ = ResolveValueLocation(kDigitizerPage, kUsageX);
    yLocation_ = ResolveValueLocation(kDigitizerPage, kUsageY);
    if (!xLocation_.known) xLocation_ = ResolveValueLocation(kGenericDesktopPage, kUsageX);
    if (!yLocation_.known) yLocation_ = ResolveValueLocation(kGenericDesktopPage, kUsageY);
    CacheButtonCapabilities();
    hasLastPosition_ = false;
    return true;
}

void Touchpad::CacheButtonCapabilities() {
    tipLinkCollections_.clear();
    tipButtonSupported_ = false;
    if (!preparsed_) return;

    HIDP_CAPS caps{};
    if (HidP_GetCaps(preparsed_, &caps) != HIDP_STATUS_SUCCESS || caps.NumberInputButtonCaps == 0) return;
    std::vector<HIDP_BUTTON_CAPS> buttonCaps(caps.NumberInputButtonCaps);
    USHORT count = caps.NumberInputButtonCaps;
    if (HidP_GetButtonCaps(HidP_Input, buttonCaps.data(), &count, preparsed_) != HIDP_STATUS_SUCCESS) return;

    for (USHORT i = 0; i < count; ++i) {
        const auto& cap = buttonCaps[i];
        if (cap.UsagePage != kDigitizerPage) continue;
        USAGE usageMin = cap.IsRange ? cap.Range.UsageMin : cap.NotRange.Usage;
        USAGE usageMax = cap.IsRange ? cap.Range.UsageMax : cap.NotRange.Usage;
        if (kUsageTip < usageMin || kUsageTip > usageMax) continue;
        tipButtonSupported_ = true;
        if (std::find(tipLinkCollections_.begin(), tipLinkCollections_.end(), cap.LinkCollection) == tipLinkCollections_.end()) {
            tipLinkCollections_.push_back(cap.LinkCollection);
        }
    }
}

Touchpad::Range Touchpad::QueryRange(UINT usagePage, UINT usage) const {
    Range range;
    if (!preparsed_) return range;
    HIDP_CAPS caps{};
    if (HidP_GetCaps(preparsed_, &caps) != HIDP_STATUS_SUCCESS || caps.NumberInputValueCaps == 0) return range;
    std::vector<HIDP_VALUE_CAPS> valueCaps(caps.NumberInputValueCaps);
    USHORT count = caps.NumberInputValueCaps;
    if (HidP_GetValueCaps(HidP_Input, valueCaps.data(), &count, preparsed_) != HIDP_STATUS_SUCCESS) return range;
    for (USHORT i = 0; i < count; ++i) {
        const auto& cap = valueCaps[i];
        if (cap.UsagePage != usagePage) continue;
        USAGE usageMin = cap.IsRange ? cap.Range.UsageMin : cap.NotRange.Usage;
        USAGE usageMax = cap.IsRange ? cap.Range.UsageMax : cap.NotRange.Usage;
        if (usage >= usageMin && usage <= usageMax) {
            range.minimum = cap.LogicalMin;
            range.maximum = cap.LogicalMax;
            range.known = range.maximum > range.minimum;
            return range;
        }
    }
    return range;
}

Touchpad::ValueLocation Touchpad::ResolveValueLocation(UINT usagePage, UINT usage) const {
    ValueLocation location;
    if (!preparsed_) return location;
    HIDP_CAPS caps{};
    if (HidP_GetCaps(preparsed_, &caps) != HIDP_STATUS_SUCCESS || caps.NumberInputValueCaps == 0) return location;
    std::vector<HIDP_VALUE_CAPS> valueCaps(caps.NumberInputValueCaps);
    USHORT count = caps.NumberInputValueCaps;
    if (HidP_GetValueCaps(HidP_Input, valueCaps.data(), &count, preparsed_) != HIDP_STATUS_SUCCESS) return location;
    for (USHORT i = 0; i < count; ++i) {
        const auto& cap = valueCaps[i];
        if (cap.UsagePage != usagePage) continue;
        const USAGE usageMin = cap.IsRange ? cap.Range.UsageMin : cap.NotRange.Usage;
        const USAGE usageMax = cap.IsRange ? cap.Range.UsageMax : cap.NotRange.Usage;
        if (usage < usageMin || usage > usageMax) continue;
        location.page = static_cast<USHORT>(usagePage);
        location.usage = static_cast<USAGE>(usage);
        location.linkCollection = cap.LinkCollection;
        location.known = true;
        return location;
    }
    return location;
}

bool Touchpad::QueryUsageValue(const ValueLocation& location, const BYTE* report, UINT length, ULONG* value) const {
    if (!preparsed_ || !location.known || !report || !value) return false;
    return HidP_GetUsageValue(HidP_Input, static_cast<USAGE>(location.page), location.linkCollection, location.usage, value,
                              preparsed_, reinterpret_cast<PCHAR>(const_cast<BYTE*>(report)), length) == HIDP_STATUS_SUCCESS;
}

Touchpad::SwitchState Touchpad::QueryButtonState(UINT usagePage, UINT usage, const BYTE* report, UINT length) const {
    SwitchState state;
    if (!preparsed_ || !report) return state;

    std::vector<USHORT> linkCollections;
    if (usagePage == kDigitizerPage && usage == kUsageTip) {
        if (!tipButtonSupported_) return state;
        linkCollections = tipLinkCollections_;
    } else {
        HIDP_CAPS caps{};
        if (HidP_GetCaps(preparsed_, &caps) != HIDP_STATUS_SUCCESS || caps.NumberInputButtonCaps == 0) return state;
        std::vector<HIDP_BUTTON_CAPS> buttonCaps(caps.NumberInputButtonCaps);
        USHORT count = caps.NumberInputButtonCaps;
        if (HidP_GetButtonCaps(HidP_Input, buttonCaps.data(), &count, preparsed_) != HIDP_STATUS_SUCCESS) return state;
        for (USHORT i = 0; i < count; ++i) {
            const auto& cap = buttonCaps[i];
            if (cap.UsagePage != usagePage) continue;
            USAGE usageMin = cap.IsRange ? cap.Range.UsageMin : cap.NotRange.Usage;
            USAGE usageMax = cap.IsRange ? cap.Range.UsageMax : cap.NotRange.Usage;
            if (usage < usageMin || usage > usageMax) continue;
            if (std::find(linkCollections.begin(), linkCollections.end(), cap.LinkCollection) == linkCollections.end()) {
                linkCollections.push_back(cap.LinkCollection);
            }
        }
    }
    if (linkCollections.empty()) linkCollections.push_back(0);

    for (USHORT linkCollection : linkCollections) {
        USAGE usages[64]{};
        ULONG usageCount = static_cast<ULONG>(std::size(usages));
        NTSTATUS status = HidP_GetUsages(HidP_Input, static_cast<USAGE>(usagePage), linkCollection, usages,
                                        &usageCount, preparsed_, reinterpret_cast<PCHAR>(const_cast<BYTE*>(report)), length);
        if (status != HIDP_STATUS_SUCCESS) continue;
        state.known = true;
        for (ULONG i = 0; i < usageCount; ++i) {
            if (usages[i] == usage) {
                state.pressed = true;
                return state;
            }
        }
        return state;
    }
    return state;
}

bool Touchpad::Start(HWND target, SampleCallback callback, std::wstring* error) {
    if (!preparsed_) {
        if (!Initialize(error)) return false;
    }
    if (!target) {
        if (error) *error = L"内部窗口未创建。";
        return false;
    }
    if (started_ && target_ == target) {
        callback_ = std::move(callback);
        return true;
    }
    target_ = target;
    callback_ = std::move(callback);

    RAWINPUTDEVICE rid{};
    rid.usUsagePage = kDigitizerPage;
    rid.usUsage = kTouchPadUsage;
    rid.dwFlags = RIDEV_INPUTSINK;
    rid.hwndTarget = target;
    if (!RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
        if (error) *error = L"无法注册触控板原始输入：" + FormatError(GetLastError());
        target_ = nullptr;
        callback_ = nullptr;
        return false;
    }
    started_ = true;
    return true;
}

void Touchpad::Stop() {
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = kDigitizerPage;
    rid.usUsage = kTouchPadUsage;
    rid.dwFlags = RIDEV_REMOVE;
    rid.hwndTarget = nullptr;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));
    target_ = nullptr;
    callback_ = nullptr;
    started_ = false;
}

void Touchpad::Shutdown() {
    Stop();
    if (preparsed_) {
        HidD_FreePreparsedData(preparsed_);
        preparsed_ = nullptr;
    }
    if (deviceHandle_ != INVALID_HANDLE_VALUE && deviceHandle_) {
        CloseHandle(deviceHandle_);
        deviceHandle_ = nullptr;
    }
    for (auto& device : devices_) device.selected = false;
    rawDevice_ = nullptr;
    product_.clear();
    deviceName_.clear();
    inputReportLength_ = 0;
    xRange_ = {};
    yRange_ = {};
    tipLinkCollections_.clear();
    rawInputBuffer_.clear();
    rawInputBuffer_.shrink_to_fit();
    devices_.clear();
    devices_.shrink_to_fit();
    tipButtonSupported_ = false;
    hasLastPosition_ = false;
    started_ = false;
}

const TouchpadDeviceInfo* Touchpad::SelectedDevice() const {
    for (const auto& device : devices_) if (device.selected) return &device;
    return nullptr;
}

void Touchpad::HandleRawInput(HRAWINPUT input) {
    if (!input || !preparsed_ || !callback_) return;
    UINT size = 0;
    if (GetRawInputData(input, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0) return;
    if (rawInputBuffer_.size() < size) rawInputBuffer_.resize(size);
    if (GetRawInputData(input, RID_INPUT, rawInputBuffer_.data(), &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) return;
    const auto* raw = reinterpret_cast<const RAWINPUT*>(rawInputBuffer_.data());
    if (raw->header.dwType != RIM_TYPEHID) return;

    const BYTE* data = raw->data.hid.bRawData;
    UINT reportSize = raw->data.hid.dwSizeHid;
    UINT count = raw->data.hid.dwCount;
    if (!reportSize || !count) return;

    ULONG frameContactCount = 0;
    bool frameContactCountKnown = false;
    for (UINT i = 0; i < count; ++i) {
        const BYTE* report = data + i * reportSize;
        ULONG tipValue = 0;
        ULONG contactCount = 0;
        ULONG contactId = 0;
        ULONG x = 0;
        ULONG y = 0;
        const bool tipValueKnown = QueryUsageValue(tipValueLocation_, report, reportSize, &tipValue);
        SwitchState tipButton = tipValueKnown ? SwitchState{} : QueryButtonState(kDigitizerPage, kUsageTip, report, reportSize);
        const bool tipKnown = tipValueKnown || tipButton.known;
        const bool tipPressed = tipValueKnown ? (tipValue != 0) : tipButton.pressed;
        const bool idKnown = QueryUsageValue(contactIdLocation_, report, reportSize, &contactId);
        bool countKnown = QueryUsageValue(contactCountLocation_, report, reportSize, &contactCount);
        const bool xKnown = QueryUsageValue(xLocation_, report, reportSize, &x);
        const bool yKnown = QueryUsageValue(yLocation_, report, reportSize, &y);

        // A Raw Input packet may bundle one report per contact. If the driver omitted
        // contact count on a later report, keep the count learned in this packet. The
        // packet's report count is also a safe lower bound for a multi-contact frame.
        if (!countKnown && frameContactCountKnown) {
            contactCount = frameContactCount;
            countKnown = true;
        }
        if (!countKnown && count > 1) {
            contactCount = count;
            countKnown = true;
        }
        if (countKnown) {
            frameContactCount = contactCount;
            frameContactCountKnown = true;
        }

        bool touched = true;
        if (tipKnown) {
            touched = tipPressed;
        } else if (countKnown) {
            touched = contactCount > 0;
        }

        if (!xKnown || !yKnown) {
            if (touched) continue;
            TouchpadSample sample;
            sample.touched = false;
            sample.positionKnown = hasLastPosition_;
            sample.tipKnown = tipKnown;
            sample.contactIdKnown = idKnown;
            sample.countKnown = countKnown;
            sample.contactCount = countKnown ? contactCount : 0;
            sample.contactId = idKnown ? contactId : 0;
            sample.x = lastX_;
            sample.y = lastY_;
            sample.logicalMinX = xRange_.known ? xRange_.minimum : 0;
            sample.logicalMaxX = xRange_.known ? xRange_.maximum : 1;
            sample.logicalMinY = yRange_.known ? yRange_.minimum : 0;
            sample.logicalMaxY = yRange_.known ? yRange_.maximum : 1;
            sample.timestamp = GetTickCount64();
            callback_(sample);
            continue;
        }

        if (touched) {
            lastX_ = static_cast<int32_t>(x);
            lastY_ = static_cast<int32_t>(y);
            hasLastPosition_ = true;
        }

        TouchpadSample sample;
        sample.touched = touched;
        sample.positionKnown = touched || hasLastPosition_;
        sample.tipKnown = tipKnown;
        sample.contactIdKnown = idKnown;
        sample.countKnown = countKnown;
        sample.contactCount = countKnown ? contactCount : 0;
        sample.contactId = idKnown ? contactId : 0;
        sample.x = touched ? static_cast<int32_t>(x) : lastX_;
        sample.y = touched ? static_cast<int32_t>(y) : lastY_;
        sample.logicalMinX = xRange_.known ? xRange_.minimum : 0;
        sample.logicalMaxX = xRange_.known ? xRange_.maximum : 1;
        sample.logicalMinY = yRange_.known ? yRange_.minimum : 0;
        sample.logicalMaxY = yRange_.known ? yRange_.maximum : 1;
        sample.timestamp = GetTickCount64();
        callback_(sample);
    }
}

std::wstring Touchpad::DescribeValueCaps() const {
    std::wstring result;
    if (!preparsed_) return L"没有已打开的触控板。\r\n";
    HIDP_CAPS caps{};
    if (HidP_GetCaps(preparsed_, &caps) != HIDP_STATUS_SUCCESS || caps.NumberInputValueCaps == 0) return result;
    std::vector<HIDP_VALUE_CAPS> valueCaps(caps.NumberInputValueCaps);
    USHORT count = caps.NumberInputValueCaps;
    if (HidP_GetValueCaps(HidP_Input, valueCaps.data(), &count, preparsed_) != HIDP_STATUS_SUCCESS) return result;
    for (USHORT i = 0; i < count; ++i) {
        const auto& cap = valueCaps[i];
        USAGE usageMin = cap.IsRange ? cap.Range.UsageMin : cap.NotRange.Usage;
        USAGE usageMax = cap.IsRange ? cap.Range.UsageMax : cap.NotRange.Usage;
        result += L"  cap page=" + std::to_wstring(cap.UsagePage) + L" usage=" + std::to_wstring(usageMin);
        if (usageMax != usageMin) result += L".." + std::to_wstring(usageMax);
        result += L" report=" + std::to_wstring(cap.ReportID) + L" link=" + std::to_wstring(cap.LinkCollection) +
                  L" bits=" + std::to_wstring(cap.BitSize) + L" logical=" + std::to_wstring(cap.LogicalMin) + L".." +
                  std::to_wstring(cap.LogicalMax) + L" count=" + std::to_wstring(cap.ReportCount) + L"\r\n";
    }
    result += L"  X 范围=" + std::to_wstring(xRange_.minimum) + L".." + std::to_wstring(xRange_.maximum) +
              L" Y 范围=" + std::to_wstring(yRange_.minimum) + L".." + std::to_wstring(yRange_.maximum) + L"\r\n";
    return result;
}

std::wstring Touchpad::DescribeButtonCaps() const {
    std::wstring result;
    if (!preparsed_) return L"没有已打开的触控板。\r\n";
    HIDP_CAPS caps{};
    if (HidP_GetCaps(preparsed_, &caps) != HIDP_STATUS_SUCCESS || caps.NumberInputButtonCaps == 0) return result;
    std::vector<HIDP_BUTTON_CAPS> buttonCaps(caps.NumberInputButtonCaps);
    USHORT count = caps.NumberInputButtonCaps;
    if (HidP_GetButtonCaps(HidP_Input, buttonCaps.data(), &count, preparsed_) != HIDP_STATUS_SUCCESS) return result;
    for (USHORT i = 0; i < count; ++i) {
        const auto& cap = buttonCaps[i];
        USAGE usageMin = cap.IsRange ? cap.Range.UsageMin : cap.NotRange.Usage;
        USAGE usageMax = cap.IsRange ? cap.Range.UsageMax : cap.NotRange.Usage;
        result += L"  button page=" + std::to_wstring(cap.UsagePage) + L" usage=" + std::to_wstring(usageMin);
        if (usageMax != usageMin) result += L".." + std::to_wstring(usageMax);
        result += L" report=" + std::to_wstring(cap.ReportID) + L" link=" + std::to_wstring(cap.LinkCollection) +
                  L" count=" + std::to_wstring(cap.ReportCount) + L"\r\n";
    }
    result += std::wstring(L"  笔尖开关（Tip Switch 0x42）：") + (tipButtonSupported_ ? L"已检测" : L"未检测") + L"\r\n";
    return result;
}

double Touchpad::AspectRatio() const {
    if (!xRange_.known || !yRange_.known) return 1.8;
    double width = static_cast<double>(xRange_.maximum - xRange_.minimum);
    double height = static_cast<double>(yRange_.maximum - yRange_.minimum);
    if (width <= 0.0 || height <= 0.0) return 1.8;
    return std::clamp(width / height, 1.0, 4.0);
}





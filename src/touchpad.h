#pragma once

#include "common.h"

#include <hidsdi.h>

struct TouchpadSample {
    bool touched{};
    bool positionKnown{};
    bool tipKnown{};
    bool contactIdKnown{};
    bool countKnown{};
    uint32_t contactCount{};
    uint32_t contactId{};
    int32_t x{};
    int32_t y{};
    int32_t logicalMinX{};
    int32_t logicalMaxX{};
    int32_t logicalMinY{};
    int32_t logicalMaxY{};
    uint64_t timestamp{};
};

struct TouchpadDeviceInfo {
    std::wstring deviceName;
    std::wstring product;
    USHORT usagePage{};
    USHORT usage{};
    USHORT inputReportLength{};
    USHORT valueCaps{};
    bool selected{};
    HANDLE rawHandle{};
};

class Touchpad {
public:
    using SampleCallback = std::function<void(const TouchpadSample&)>;

    Touchpad() = default;
    ~Touchpad();

    Touchpad(const Touchpad&) = delete;
    Touchpad& operator=(const Touchpad&) = delete;

    bool Initialize(std::wstring* error = nullptr);
    void Shutdown();
    bool Start(HWND target, SampleCallback callback, std::wstring* error = nullptr);
    void Stop();
    void HandleRawInput(HRAWINPUT input);

    bool Ready() const { return preparsed_ != nullptr; }
    bool Started() const { return started_; }
    const std::wstring& Product() const { return product_; }
    const std::wstring& DeviceName() const { return deviceName_; }
    double AspectRatio() const;
    const std::vector<TouchpadDeviceInfo>& Devices() const { return devices_; }
    const TouchpadDeviceInfo* SelectedDevice() const;
    std::wstring DescribeValueCaps() const;
    std::wstring DescribeButtonCaps() const;

    static std::vector<TouchpadDeviceInfo> EnumerateDevices();

private:
    struct Range {
        int32_t minimum{};
        int32_t maximum{};
        bool known{};
    };

    struct SwitchState {
        bool known{};
        bool pressed{};
    };

    struct ValueLocation {
        USHORT page{};
        USAGE usage{};
        USHORT linkCollection{};
        bool known{};
    };

    bool OpenDevice(const std::wstring& path, std::wstring* error);
    void CacheButtonCapabilities();
    ValueLocation ResolveValueLocation(UINT usagePage, UINT usage) const;
    bool QueryUsageValue(const ValueLocation& location, const BYTE* report, UINT length, ULONG* value) const;
    SwitchState QueryButtonState(UINT usagePage, UINT usage, const BYTE* report, UINT length) const;
    Range QueryRange(UINT usagePage, UINT usage) const;

    HANDLE rawDevice_{};
    HANDLE deviceHandle_{};
    PHIDP_PREPARSED_DATA preparsed_{};
    HWND target_{};
    SampleCallback callback_{};
    std::vector<BYTE> rawInputBuffer_;
    std::vector<TouchpadDeviceInfo> devices_;
    std::wstring product_;
    std::wstring deviceName_;
    Range xRange_;
    Range yRange_;
    USHORT inputReportLength_{};
    std::vector<USHORT> tipLinkCollections_;
    bool tipButtonSupported_{};
    ValueLocation tipValueLocation_;
    ValueLocation contactIdLocation_;
    ValueLocation contactCountLocation_;
    ValueLocation xLocation_;
    ValueLocation yLocation_;
    int32_t lastX_{};
    int32_t lastY_{};
    bool hasLastPosition_{};
    bool started_{};
};



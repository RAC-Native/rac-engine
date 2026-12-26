// rac/pad/dualsense.cpp — the DualSense's output report (see dualsense.h). Host code, not a port.
// From src/host/dualsense.cpp of rac1-native-game native/1.0 7d914d55 and main 4b03be95 (last changed 1ef49f0b, 2026-10-30)
// and of rac3-native-game 124035e: the same code apart from names. Moved here in stage A0 (docs/DESIGN.md section 8).
#include <rac/pad/dualsense.h>

#include <rac/core/env.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

#if defined(__linux__) && !defined(__ANDROID__)
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <sys/ioctl.h>
#include <unistd.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <vector>
#endif

namespace rac::dualsense {

namespace {
constexpr size_t kCommon = 47;
constexpr uint16_t kSony = 0x054c, kDualSense = 0x0ce6, kDualSenseEdge = 0x0df2;
constexpr uint16_t kDs4[] = {0x05c4, 0x09cc, 0x0ba0};
bool ds4_product(uint16_t p) { return p == kDs4[0] || p == kDs4[1] || p == kDs4[2]; }

struct Ids {
    uint16_t bus = 0, vendor = 0, product = 0;
};

// orig: (host) the bus, vendor and product of a GLFW GUID (little-endian 16-bit words at bytes 0, 4 and 8: Linux's
// evdev GUIDs and Windows' DirectInput ones alike)
bool guid_ids(const std::string& guid, Ids& ids) {
    if (guid.size() < 20) return false;
    auto byte = [&guid](int i) { return static_cast<uint16_t>(std::strtoul(guid.substr(static_cast<size_t>(i) * 2, 2).c_str(), nullptr, 16)); };
    ids.bus = static_cast<uint16_t>(byte(0) | (byte(1) << 8));
    ids.vendor = static_cast<uint16_t>(byte(4) | (byte(5) << 8));
    ids.product = static_cast<uint16_t>(byte(8) | (byte(9) << 8));
    return true;
}

}  // namespace

struct Device {
    std::string guid;               // the pad opened (or tried)
    bool ds4 = false;               // a DualShock 4 (its reports, dualsense.h)
    bool bt = false;                // Bluetooth: report 0x31
    uint8_t seq = 0;                // its sequence number
    bool written = false;           // `last` holds the last common part written
    uint8_t last[kCommon] = {};
    bool v2 = true;                 // the firmware's rumble (dualsense.h)
    uint8_t neutral[3] = {0, 0, 128};  // the light bar before the game took it (hid-playstation's default: blue)
    std::FILE* fake = nullptr;      // <prefix>DUALSENSE_OUT
#if defined(__linux__) && !defined(__ANDROID__)
    int fd = -1;
#elif defined(_WIN32)
    HANDLE h = INVALID_HANDLE_VALUE;
    size_t out_len = 0;             // the device's output report length (WriteFile takes exactly that many bytes)
    OVERLAPPED ov{};
    bool pending = false;           // a write not finished yet
    std::vector<uint8_t> buf;
#endif
    uint64_t written_ms = 0;       // (Windows) the last output report's time, GetTickCount64
};

namespace {
Device g_dev;  // (open / write / close's: the pad the rumble drives)

// orig: (host) the version of the firmware's update (feature report 0x20, its bytes 44..45, as hid-playstation's
// dualsense_get_firmware_info) chooses the rumble: from 2.21 on (0x0215), and always on the Edge, the newer one
void firmware(Device& d, const uint8_t* buf, size_t n, uint16_t product) {
    if (product == kDualSenseEdge) {
        d.v2 = true;
    } else if (n >= 46 && buf[0] == 0x20) {
        const unsigned update = buf[44] | (buf[45] << 8);
        d.v2 = update >= 0x0215;
    }
}
}  // namespace

// orig: (host) (dualsense.h)
Trigger trigger(int kind, uint8_t a, uint8_t b, uint8_t c) {
    Trigger t;
    switch (kind) {
        case 1:  // resistance from a position
            t.mode = 0x01;
            t.p[0] = a;
            t.p[1] = b;
            break;
        case 2:  // a section: stiff from `a` to `b`, then giving way
            t.mode = 0x02;
            t.p[0] = a;
            t.p[1] = b;
            t.p[2] = c;
            break;
        case 3:  // vibration past a position
            t.mode = 0x06;
            t.p[0] = a;
            t.p[1] = b;
            t.p[2] = c;
            break;
        default:
            break;  // off (0x05)
    }
    return t;
}

// orig: (host) (dualsense.h)
uint32_t crc32(uint32_t crc, const uint8_t* p, size_t n) {
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) {
        crc ^= p[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// orig: (host) (dualsense.h)
void common(const State& s, uint8_t* out) {
    std::memset(out, 0, kCommon);
    if (s.motors) {
        out[0] = 0x02;  // haptics select: the actuators as rumble motors
        if (s.vibration_v2) out[38] |= 0x04;
        else out[0] |= 0x01;
        out[2] = s.right;
        out[3] = s.left;
    }
    if (s.player_leds_on) {
        out[1] |= 0x10;
        out[43] = s.player_leds;
    }
    if (s.triggers) {
        out[0] |= 0x04 | 0x08;
        out[10] = s.r2.mode;
        std::memcpy(out + 11, s.r2.p, 10);
        out[21] = s.l2.mode;
        std::memcpy(out + 22, s.l2.p, 10);
    }
    if (s.lightbar) {
        out[1] |= 0x04;
        out[44] = s.red;
        out[45] = s.green;
        out[46] = s.blue;
    }
}

// orig: (host) (dualsense.h)
void report_usb(const State& s, uint8_t* out) {
    std::memset(out, 0, kUsbSize);
    out[0] = 0x02;
    common(s, out + 1);
}

// orig: (host) (dualsense.h)
void report_bt(const State& s, uint8_t seq, uint8_t* out) {
    std::memset(out, 0, kBtSize);
    out[0] = 0x31;
    out[1] = static_cast<uint8_t>((seq & 0xf) << 4);
    out[2] = 0x10;
    common(s, out + 3);
    const uint8_t seed = 0xa2;  // (the Bluetooth HID header of an output report)
    const uint32_t c = crc32(crc32(0, &seed, 1), out, kBtSize - 4);
    out[74] = static_cast<uint8_t>(c);
    out[75] = static_cast<uint8_t>(c >> 8);
    out[76] = static_cast<uint8_t>(c >> 16);
    out[77] = static_cast<uint8_t>(c >> 24);
}

namespace {
// orig: (host) a DualShock 4's common part (31 bytes)
void ds4_common(const State& s, uint8_t* out) {
    std::memset(out, 0, 31);
    if (s.motors) {
        out[0] |= 0x01;
        out[3] = s.right;
        out[4] = s.left;
    }
    if (s.lightbar) {
        out[0] |= 0x02;
        out[5] = s.red;
        out[6] = s.green;
        out[7] = s.blue;
    }
}
}  // namespace

// orig: (host) (dualsense.h)
void report_ds4_usb(const State& s, uint8_t* out) {
    std::memset(out, 0, kDs4UsbSize);
    out[0] = 0x05;
    ds4_common(s, out + 1);
}

// orig: (host) (dualsense.h)
void report_ds4_bt(const State& s, uint8_t* out) {
    std::memset(out, 0, kBtSize);
    out[0] = 0x11;
    out[1] = 0xc0;  // (hid-playstation's DS4_OUTPUT_HWCTL_HID | DS4_OUTPUT_HWCTL_CRC32)
    ds4_common(s, out + 3);
    const uint8_t seed = 0xa2;
    const uint32_t c = crc32(crc32(0, &seed, 1), out, kBtSize - 4);
    out[74] = static_cast<uint8_t>(c);
    out[75] = static_cast<uint8_t>(c >> 8);
    out[76] = static_cast<uint8_t>(c >> 16);
    out[77] = static_cast<uint8_t>(c >> 24);
}

// orig: (host) (dualsense.h)
uint8_t player_pattern(int n) {
    static constexpr uint8_t kPatterns[5] = {0x04, 0x0a, 0x15, 0x1b, 0x1f};  // (hid-playstation's player_ids)
    return n >= 1 && n <= 5 ? kPatterns[n - 1] : 0;
}

// orig: (host) (dualsense.h)
bool is_dualshock4(const std::string& guid) {
    Ids ids;
    return guid_ids(guid, ids) && ids.vendor == kSony && ds4_product(ids.product);
}

// orig: (host) (dualsense.h)
bool is_dualsense(const std::string& guid) {
    if (std::getenv(RAC_ENV("DUALSENSE_OUT")) != nullptr) return !guid.empty();
    Ids ids;
    return guid_ids(guid, ids) && ids.vendor == kSony && (ids.product == kDualSense || ids.product == kDualSenseEdge);
}

// orig: (host) (dualsense.h)
void lightbar_neutral(uint8_t& r, uint8_t& g, uint8_t& b) {
    r = g_dev.neutral[0];
    g = g_dev.neutral[1];
    b = g_dev.neutral[2];
}

// orig: (host) (dualsense.h)
int decode_bt(const uint8_t* p, size_t n, Input& out) {
    const uint8_t *sticks, *buttons;
    uint8_t l2, r2;
    if (n >= kBtSize && p[0] == 0x31) {
        const uint8_t seed = 0xa1;  // (the Bluetooth HID header of an input report)
        const uint32_t c = crc32(crc32(0, &seed, 1), p, kBtSize - 4);
        const uint32_t got = p[74] | (static_cast<uint32_t>(p[75]) << 8) | (static_cast<uint32_t>(p[76]) << 16) | (static_cast<uint32_t>(p[77]) << 24);
        if (c != got) return 0;
        sticks = p + 2;
        l2 = p[6];
        r2 = p[7];
        buttons = p + 9;
    } else if (n >= 10 && p[0] == 0x01) {
        sticks = p + 1;
        buttons = p + 5;
        l2 = p[8];
        r2 = p[9];
    } else {
        return 0;
    }
    auto axis = [](uint8_t v) { return static_cast<float>(v) / 127.5f - 1.0f; };
    for (int i = 0; i < 4; ++i) out.axes[i] = axis(sticks[i]);
    out.axes[4] = axis(l2);
    out.axes[5] = axis(r2);
    const uint8_t b0 = buttons[0], b1 = buttons[1], b2 = buttons[2], hat = b0 & 0xf;
    const bool held[15] = {
        (b0 & 0x20) != 0, (b0 & 0x40) != 0, (b0 & 0x10) != 0, (b0 & 0x80) != 0,  // cross, circle, square, triangle: a b x y
        (b1 & 0x01) != 0, (b1 & 0x02) != 0, (b1 & 0x10) != 0, (b1 & 0x20) != 0,  // L1 R1 Create Options
        (b2 & 0x01) != 0, (b1 & 0x40) != 0, (b1 & 0x80) != 0,                    // PS L3 R3
        hat == 7 || hat == 0 || hat == 1, hat >= 1 && hat <= 3, hat >= 3 && hat <= 5, hat >= 5 && hat <= 7,  // up right down left
    };
    std::memcpy(out.buttons, held, sizeof held);
    return p[0];
}

// orig: (host) (dualsense.h)
int BtInput::feed(const uint8_t* p, size_t n, uint64_t ms) {
    const int id = decode_bt(p, n, in_);
    if (id != 0) last_ = ms;
    if (id == 0x31) full_ = true;
    return id;
}

// orig: (host) (dualsense.h)
bool BtInput::state(uint64_t ms, Input& out) const {
    if (!full_) return false;
    out = ms - last_ > kSilentMs ? Input{} : in_;
    return true;
}

// orig: (host) the report for `st` (a DualSense's or a DualShock 4's, USB or Bluetooth) in `buf`: its size; `c` its common
// part (what is compared with the last one written)
static size_t device_report(Device& d, const State& st, uint8_t* buf, uint8_t* c, bool usb) {
    if (d.ds4) {
        std::memset(c, 0, kCommon);
        ds4_common(st, c);
        if (usb || !d.bt) {
            report_ds4_usb(st, buf);
            return kDs4UsbSize;
        }
        report_ds4_bt(st, buf);
        return kBtSize;
    }
    common(st, c);
    if (usb || !d.bt) {
        report_usb(st, buf);
        return kUsbSize;
    }
    report_bt(st, d.seq, buf);
    return kBtSize;
}

// (the platforms' own: a device opened, written, closed)
static bool device_open_into(Device& d, const std::string& guid, int nth);
static bool device_write_into(Device& d, const State& s, bool now);
static void device_close_into(Device& d);

#if defined(__linux__) && !defined(__ANDROID__)
namespace {
// orig: (host) a sysfs file's first line
std::string read_line(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "r");
    if (f == nullptr) return {};
    char buf[256] = {};
    const bool ok = std::fgets(buf, sizeof buf, f) != nullptr;
    std::fclose(f);
    if (!ok) return {};
    std::string s = buf;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

// orig: (host) the light bar's colour the kernel set (its LED class device, "<input>:rgb:indicator": multi_intensity)
void read_neutral(Device& d, const std::string& dev) {
    DIR* dir = opendir((dev + "/leds").c_str());
    if (dir == nullptr) return;
    while (const dirent* e = readdir(dir)) {
        const std::string name = e->d_name;
        if (name.find(":rgb:indicator") == std::string::npos) continue;
        unsigned r = 0, g = 0, b = 0;
        if (std::sscanf(read_line(dev + "/leds/" + name + "/multi_intensity").c_str(), "%u %u %u", &r, &g, &b) == 3) {
            d.neutral[0] = static_cast<uint8_t>(r > 255 ? 255 : r);
            d.neutral[1] = static_cast<uint8_t>(g > 255 ? 255 : g);
            d.neutral[2] = static_cast<uint8_t>(b > 255 ? 255 : b);
        }
        break;
    }
    closedir(dir);
}
}  // namespace

// orig: (host) (dualsense.h)
bool device_open_into(Device& d, const std::string& guid, int nth) {
    device_close_into(d);
    d = Device{};
    d.guid = guid;
    Ids ids;
    const bool have_ids = guid_ids(guid, ids);
    d.ds4 = have_ids && ids.vendor == kSony && ds4_product(ids.product);
    const char* kind = d.ds4 ? "DualShock 4" : "DualSense";
    if (const char* path = std::getenv(RAC_ENV("DUALSENSE_OUT"))) {
        const std::string out = nth > 0 ? std::string(path) + "." + std::to_string(nth) : path;
        d.fake = std::fopen(out.c_str(), "ab");
        std::printf("[rumble] %s output reports to %s (testing)\n", kind, out.c_str());
        std::fflush(stdout);
        return d.fake != nullptr;
    }
    if (!have_ids) return false;
    DIR* dir = opendir("/sys/class/hidraw");
    if (dir == nullptr) return false;
    // (the nodes in their numbers' order: the `nth` of the pads of this model)
    std::vector<std::pair<int, std::string>> names;
    while (const dirent* e = readdir(dir)) {
        const std::string name = e->d_name;
        if (name.rfind("hidraw", 0) == 0) names.emplace_back(std::atoi(name.c_str() + 6), name);
    }
    closedir(dir);
    std::sort(names.begin(), names.end());
    std::string node, why = "no hidraw node";
    int seen = 0;
    for (const auto& [number, name] : names) {
        const std::string dev = "/sys/class/hidraw/" + name + "/device";
        std::FILE* f = std::fopen((dev + "/uevent").c_str(), "r");
        if (f == nullptr) continue;
        unsigned bus = 0, vendor = 0, product = 0;
        char line[256];
        bool match = false;
        while (std::fgets(line, sizeof line, f) != nullptr)
            if (std::sscanf(line, "HID_ID=%x:%x:%x", &bus, &vendor, &product) == 3)
                match = vendor == ids.vendor && product == ids.product && (bus == ids.bus || ids.bus == 0);
        std::fclose(f);
        if (!match || seen++ != nth) continue;
        const std::string path = "/dev/" + name;
        const int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            why = path + ": " + std::strerror(errno) + (errno == EACCES ? " (no udev rule gives this user the pad's hidraw node)" : "");
            break;
        }
        d.fd = fd;
        d.bt = bus == 0x05;
        node = path;
        if (!d.ds4) {
            uint8_t buf[64] = {0x20};
            const int n = ioctl(fd, HIDIOCGFEATURE(sizeof buf), buf);
            firmware(d, buf, n > 0 ? static_cast<size_t>(n) : 0, ids.product);
        }
        read_neutral(d, dev);
        break;
    }
    if (d.fd < 0) {
        std::printf("[rumble] %s: %s; the kernel's force feedback instead (no adaptive triggers, no light bar)\n", kind, why.c_str());
        std::fflush(stdout);
        return false;
    }
    std::printf("[rumble] %s: %s (%s, %s), output reports\n", node.c_str(), kind, d.bt ? "Bluetooth" : "USB",
                d.ds4 ? "light bar" : d.v2 ? "firmware 2.21+ rumble" : "older firmware's rumble");
    std::fflush(stdout);
    return true;
}

// orig: (host) (dualsense.h)
bool device_write_into(Device& d, const State& s, bool) {
    State st = s;
    st.vibration_v2 = d.v2;
    uint8_t c[kCommon];
    uint8_t buf[kBtSize];
    const size_t n = device_report(d, st, buf, c, d.fake != nullptr);
    if (d.written && std::memcmp(c, d.last, kCommon) == 0) return true;
    if (d.fake != nullptr) {
        std::fwrite(buf, 1, n, d.fake);
        std::fflush(d.fake);
    } else if (d.fd >= 0) {
        if (::write(d.fd, buf, n) != static_cast<ssize_t>(n)) {
            if (errno == ENODEV) device_close_into(d);
            return false;  // (EAGAIN: tried again next frame)
        }
        d.seq = static_cast<uint8_t>((d.seq + 1) & 0xf);
    } else {
        return false;
    }
    std::memcpy(d.last, c, kCommon);
    d.written = true;
    return true;
}

// orig: (host) (dualsense.h)
void device_close_into(Device& d) {
    if (d.fd >= 0) ::close(d.fd);
    d.fd = -1;
    if (d.fake != nullptr) std::fclose(d.fake);
    d.fake = nullptr;
    d.written = false;
}

#elif defined(_WIN32)
namespace {
// hid.dll's (hidsdi.h / hidpi.h, declared here: not every toolchain ships the headers)
struct HiddAttributes {
    ULONG Size;
    USHORT VendorID, ProductID, VersionNumber;
};
struct HidpCaps {
    USHORT Usage, UsagePage, InputReportByteLength, OutputReportByteLength, FeatureReportByteLength;
    USHORT Reserved[17];
    USHORT Counts[10];
};
struct Hid {
    void(WINAPI* get_guid)(GUID*) = nullptr;
    BOOLEAN(WINAPI* attributes)(HANDLE, HiddAttributes*) = nullptr;
    BOOLEAN(WINAPI* preparsed)(HANDLE, void**) = nullptr;
    BOOLEAN(WINAPI* free_preparsed)(void*) = nullptr;
    LONG(WINAPI* caps)(void*, HidpCaps*) = nullptr;
    BOOLEAN(WINAPI* feature)(HANDLE, void*, ULONG) = nullptr;
    decltype(&SetupDiGetClassDevsW) devs = nullptr;
    decltype(&SetupDiEnumDeviceInterfaces) enum_if = nullptr;
    decltype(&SetupDiGetDeviceInterfaceDetailW) detail = nullptr;
    decltype(&SetupDiDestroyDeviceInfoList) destroy = nullptr;
    bool ok = false;
};
// orig: (host) hid.dll and setupapi.dll, loaded when first needed
const Hid& hid() {
    static const Hid h = [] {
        Hid r;
        HMODULE m = LoadLibraryA("hid.dll"), s = LoadLibraryA("setupapi.dll");
        if (m == nullptr || s == nullptr) return r;
        auto get = [](HMODULE mod, const char* n) { return reinterpret_cast<void*>(GetProcAddress(mod, n)); };
        r.get_guid = reinterpret_cast<decltype(r.get_guid)>(get(m, "HidD_GetHidGuid"));
        r.attributes = reinterpret_cast<decltype(r.attributes)>(get(m, "HidD_GetAttributes"));
        r.preparsed = reinterpret_cast<decltype(r.preparsed)>(get(m, "HidD_GetPreparsedData"));
        r.free_preparsed = reinterpret_cast<decltype(r.free_preparsed)>(get(m, "HidD_FreePreparsedData"));
        r.caps = reinterpret_cast<decltype(r.caps)>(get(m, "HidP_GetCaps"));
        r.feature = reinterpret_cast<decltype(r.feature)>(get(m, "HidD_GetFeature"));
        r.devs = reinterpret_cast<decltype(r.devs)>(get(s, "SetupDiGetClassDevsW"));
        r.enum_if = reinterpret_cast<decltype(r.enum_if)>(get(s, "SetupDiEnumDeviceInterfaces"));
        r.detail = reinterpret_cast<decltype(r.detail)>(get(s, "SetupDiGetDeviceInterfaceDetailW"));
        r.destroy = reinterpret_cast<decltype(r.destroy)>(get(s, "SetupDiDestroyDeviceInfoList"));
        r.ok = r.get_guid && r.attributes && r.preparsed && r.free_preparsed && r.caps && r.feature && r.devs && r.enum_if && r.detail &&
               r.destroy;
        return r;
    }();
    return h;
}

// orig: (host) the first HID device with the vendor and product of `ids` and its output report (a DualSense's 48 bytes, a DualShock 4's 32, over USB) that `want`
// (its capabilities, whether it is on Bluetooth, its path) takes, opened for overlapped reads and writes; none: INVALID_HANDLE_VALUE
template <typename Want>
HANDLE find_device(const Ids& ids, HidpCaps& caps, Want want) {
    const Hid& h = hid();
    if (!h.ok) return INVALID_HANDLE_VALUE;
    GUID hid_guid;
    h.get_guid(&hid_guid);
    HDEVINFO set = h.devs(&hid_guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return INVALID_HANDLE_VALUE;
    HANDLE found = INVALID_HANDLE_VALUE;
    SP_DEVICE_INTERFACE_DATA itf{};
    itf.cbSize = sizeof itf;
    for (DWORD i = 0; found == INVALID_HANDLE_VALUE && h.enum_if(set, nullptr, &hid_guid, i, &itf); ++i) {
        DWORD size = 0;
        h.detail(set, &itf, nullptr, 0, &size, nullptr);
        if (size == 0) continue;
        std::vector<uint8_t> mem(size);
        auto* det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(mem.data());
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!h.detail(set, &itf, det, size, nullptr, nullptr)) continue;
        HANDLE dev = CreateFileW(det->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OVERLAPPED, nullptr);
        if (dev == INVALID_HANDLE_VALUE) continue;
        HiddAttributes a{};
        a.Size = sizeof a;
        void* pp = nullptr;
        bool match = h.attributes(dev, &a) && a.VendorID == ids.vendor && a.ProductID == ids.product && h.preparsed(dev, &pp);
        if (match) {
            match = h.caps(pp, &caps) >= 0 && caps.OutputReportByteLength >= (ds4_product(ids.product) ? kDs4UsbSize : 48);  // (HIDP_STATUS_SUCCESS is positive)
            h.free_preparsed(pp);
        }
        // (USB: 48 bytes, the Edge 64; Bluetooth: its biggest report's, past 64)
        if (match && want(caps, caps.OutputReportByteLength > 64, std::wstring(det->DevicePath))) found = dev;
        else CloseHandle(dev);
    }
    h.destroy(set);
    return found;
}

// The pad's input over Bluetooth (dualsense.h): a handle of its own, so that its reads and the output's writes share nothing
struct Reader {
    std::string guid;               // the pad looked for
    Ids ids;
    std::wstring path;              // the device opened: the only Bluetooth one an output report may go to
    HANDLE h = INVALID_HANDLE_VALUE;
    OVERLAPPED ov{};
    bool pending = false;           // a read not finished yet (ov and buf are the system's until then)
    std::vector<uint8_t> buf;
    BtInput in;
    int last_id = -1;               // the last report's id (the log)
    bool was_full = false;          // lost while in the full mode: GLFW's state is not to be trusted until it is found again
    int tries = 0;                  // the openings left
    uint64_t next_try = 0;          // (GetTickCount64)
} g_in;
constexpr int kTries = 5;
constexpr uint64_t kGapLogMs = 100;  // a gap between the full mode's reports worth a line
constexpr uint64_t kBtWriteMs = 30;  // the least time between two output reports over Bluetooth
constexpr uint64_t kRetryMs = 2000;
bool g_bt_written = false;          // an output report was sent to the Bluetooth pad (the log)
uint64_t g_bt_out_ms = 0;           // the last one's time (the log)

// orig: (host) <prefix>DUALSENSE_BT=0: a Bluetooth DualSense is left to DirectInput, read and written by nothing here
bool bt_off() {
    static const bool off = [] { const char* e = std::getenv(RAC_ENV("DUALSENSE_BT")); return e != nullptr && e[0] == '0'; }();
    return off;
}

// orig: (host) the reader's handle closed, its read stopped first
void reader_close() {
    if (g_in.h != INVALID_HANDLE_VALUE) {
        if (g_in.pending) {
            DWORD got = 0;
            CancelIoEx(g_in.h, &g_in.ov);
            GetOverlappedResult(g_in.h, &g_in.ov, &got, TRUE);
        }
        CloseHandle(g_in.h);
    }
    if (g_in.ov.hEvent != nullptr) CloseHandle(g_in.ov.hEvent);
    g_in.h = INVALID_HANDLE_VALUE;
    g_in.ov = OVERLAPPED{};
    g_in.pending = false;
}

// orig: (host) the reader's device looked for and opened (nothing is asked of the pad: it stays in the mode it is in)
void reader_open() {
    --g_in.tries;
    HidpCaps caps{};
    bool usb = false;
    HANDLE dev = find_device(g_in.ids, caps, [&usb](const HidpCaps&, bool bt, const std::wstring& path) {
        usb |= !bt;
        if (bt) g_in.path = path;
        return bt;
    });
    if (dev == INVALID_HANDLE_VALUE) {
        if (usb) {  // (GLFW's state and the output reports, as ever)
            g_in.tries = 0;
            g_in.was_full = false;
        } else if (g_in.tries == 0) {
            g_in.was_full = false;
            std::printf("[controls] DualSense: its HID device could not be opened; the pad is read through DirectInput\n");
            std::fflush(stdout);
        }
        return;
    }
    g_in.h = dev;
    g_in.buf.assign(caps.InputReportByteLength > kBtSize ? caps.InputReportByteLength : kBtSize, 0);
    g_in.ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_in.in = BtInput{};
    g_in.last_id = -1;
    g_in.was_full = false;
    g_in.tries = kTries;
    g_bt_written = false;
    std::printf("[controls] DualSense over Bluetooth: its HID device opened (input reports of %u bytes)\n", caps.InputReportByteLength);
    std::fflush(stdout);
}

// orig: (host) every report that has come read, without waiting; false when the device is lost
bool reader_drain(uint64_t now) {
    for (int i = 0; i < 256; ++i) {
        if (!g_in.pending) {
            ResetEvent(g_in.ov.hEvent);
            if (!ReadFile(g_in.h, g_in.buf.data(), static_cast<DWORD>(g_in.buf.size()), nullptr, &g_in.ov) && GetLastError() != ERROR_IO_PENDING)
                return false;
            g_in.pending = true;
        }
        DWORD got = 0;
        if (!GetOverlappedResult(g_in.h, &g_in.ov, &got, FALSE)) {
            if (GetLastError() == ERROR_IO_INCOMPLETE) return true;
            g_in.pending = false;
            return false;
        }
        g_in.pending = false;
        const bool was = g_in.in.full();
        const uint64_t gap = now - g_in.in.last();
        const int id = g_in.in.feed(g_in.buf.data(), got, now);
        static int gaps = 0;  // (a link that loses the pad for a moment: #191)
        if (id != 0 && was && gap >= kGapLogMs && gaps < 50) {
            ++gaps;
            std::printf("[controls] DualSense over Bluetooth: no input report for %llu ms%s; the last output report %llu ms ago\n",
                        static_cast<unsigned long long>(gap), gap > BtInput::kSilentMs ? " (everything let go meanwhile)" : "",
                        static_cast<unsigned long long>(now - g_bt_out_ms));
            std::fflush(stdout);
        }
        if (id == g_in.last_id) continue;
        static int logged = 0;  // (damaged reports could come and go)
        if (logged++ < 20) {
            std::printf("[controls] DualSense over Bluetooth: input report 0x%02x, %lu bytes%s (%s the game's first own request to the pad)%s\n", g_in.buf[0],
                        static_cast<unsigned long>(got), id == 0 ? ", not understood" : "", g_bt_written ? "after" : "before",
                        !was && g_in.in.full() ? ": the pad is read from it now, not through DirectInput" : "");
            std::fflush(stdout);
        }
        g_in.last_id = id;
    }
    return true;
}
}  // namespace

// orig: (host) (dualsense.h)
bool input_poll(const std::string& guid, Input& out) {
    if (guid != g_in.guid) {
        reader_close();
        g_in = Reader{};
        g_in.guid = guid;
        if (!bt_off() && guid_ids(guid, g_in.ids) && g_in.ids.vendor == kSony) g_in.tries = kTries;
    }
    const uint64_t now = GetTickCount64();
    if (g_in.h == INVALID_HANDLE_VALUE && g_in.tries > 0 && now >= g_in.next_try) {
        g_in.next_try = now + kRetryMs;
        reader_open();
    }
    if (g_in.h != INVALID_HANDLE_VALUE && !reader_drain(now)) {
        std::printf("[controls] DualSense over Bluetooth: lost (error %lu)\n", static_cast<unsigned long>(GetLastError()));
        std::fflush(stdout);
        g_in.was_full = g_in.in.full();
        reader_close();
        g_in.in = BtInput{};
        g_in.next_try = now + kRetryMs;
    }
    if (g_in.h == INVALID_HANDLE_VALUE) {
        if (g_in.was_full) out = Input{};
        return g_in.was_full;
    }
    return g_in.in.state(now, out);
}

// orig: (host) (dualsense.h)
void input_close() {
    reader_close();
    g_in = Reader{};
}

// orig: (host) (dualsense.h)
bool device_open_into(Device& d, const std::string& guid, int nth) {
    device_close_into(d);
    d = Device{};
    d.guid = guid;
    Ids ids;
    const bool have_ids = guid_ids(guid, ids);
    d.ds4 = have_ids && ids.vendor == kSony && ds4_product(ids.product);
    const char* kind = d.ds4 ? "DualShock 4" : "DualSense";
    if (const char* path = std::getenv(RAC_ENV("DUALSENSE_OUT"))) {
        const std::string out = nth > 0 ? std::string(path) + "." + std::to_string(nth) : path;
        d.fake = std::fopen(out.c_str(), "ab");
        std::printf("[rumble] %s output reports to %s (testing)\n", kind, out.c_str());
        std::fflush(stdout);
        return d.fake != nullptr;
    }
    if (!have_ids) return false;
    HidpCaps caps{};
    int seen = 0;
    bool bt_skipped = false;  // (a Bluetooth pad whose input is not read here: an output report would silence it, dualsense.h)
    d.h = find_device(ids, caps, [&](const HidpCaps&, bool bt, const std::wstring& path) {
        if (seen++ != nth) return false;  // (the `nth` of the pads of this model)
        // (a DualShock 4's input over Bluetooth is never read here, and an output report changes its mode too)
        const bool skip = bt && (d.ds4 || g_in.h == INVALID_HANDLE_VALUE || g_in.guid != guid || g_in.path != path);
        bt_skipped |= skip;
        return !skip;
    });
    if (d.h != INVALID_HANDLE_VALUE) {
        d.out_len = caps.OutputReportByteLength;
        d.bt = caps.OutputReportByteLength > 64;  // (USB: 48 bytes; Bluetooth: its biggest report's, past 64)
        d.ov.hEvent = CreateEventW(nullptr, TRUE, TRUE, nullptr);
        if (d.bt) g_bt_written = true;  // (the feature report read below may be enough to change the pad's mode)
        std::vector<uint8_t> fbuf(caps.FeatureReportByteLength > 64 ? caps.FeatureReportByteLength : 64, 0);
        fbuf[0] = 0x20;
        if (!d.ds4) firmware(d, fbuf.data(), hid().feature(d.h, fbuf.data(), static_cast<ULONG>(fbuf.size())) ? fbuf.size() : 0, ids.product);
    } else if (bt_skipped) {
        std::printf("[rumble] %s over Bluetooth: no output reports (its input is left to DirectInput); no vibration\n", kind);
        std::fflush(stdout);
        return false;
    }
    if (d.h == INVALID_HANDLE_VALUE) {
        std::printf("[rumble] %s: no HID device opened; XInput instead (no adaptive triggers, no light bar)\n", kind);
        std::fflush(stdout);
        return false;
    }
    std::printf("[rumble] %s (%s, %s), output reports\n", kind, d.bt ? "Bluetooth" : "USB",
                d.ds4 ? "light bar" : d.v2 ? "firmware 2.21+ rumble" : "older firmware's rumble");
    std::fflush(stdout);
    return true;
}

// orig: (host) (dualsense.h)
bool device_write_into(Device& d, const State& s, bool now) {
    State st = s;
    st.vibration_v2 = d.v2;
    uint8_t c[kCommon];
    uint8_t buf[kBtSize];
    const size_t n = device_report(d, st, buf, c, d.fake != nullptr);
    if (d.written && std::memcmp(c, d.last, kCommon) == 0) return true;
    if (d.fake != nullptr) {
        std::fwrite(buf, 1, n, d.fake);
        std::fflush(d.fake);
    } else if (d.h != INVALID_HANDLE_VALUE) {
        if (d.pending) {  // the last write still going: this one waits for a later frame
            DWORD done = 0;
            if (!GetOverlappedResult(d.h, &d.ov, &done, FALSE)) {
                if (GetLastError() == ERROR_IO_INCOMPLETE) return false;
            }
            d.pending = false;
        }
        // (Bluetooth: one report each kBtWriteMs at most, the latest state's: one a frame while a vibration fades takes the
        // link's time from the pad's own input reports)
        const uint64_t ms = GetTickCount64();
        if (d.bt && !now && d.written && ms - d.written_ms < kBtWriteMs) return false;
        d.written_ms = ms;
        if (d.bt) g_bt_out_ms = ms;
        d.buf.assign(d.out_len, 0);
        std::memcpy(d.buf.data(), buf, n < d.out_len ? n : d.out_len);
        ResetEvent(d.ov.hEvent);
        if (!WriteFile(d.h, d.buf.data(), static_cast<DWORD>(d.out_len), nullptr, &d.ov)) {
            if (GetLastError() != ERROR_IO_PENDING) {
                if (GetLastError() == ERROR_DEVICE_NOT_CONNECTED) device_close_into(d);
                return false;
            }
            d.pending = true;
        }
        d.seq = static_cast<uint8_t>((d.seq + 1) & 0xf);
    } else {
        return false;
    }
    std::memcpy(d.last, c, kCommon);
    d.written = true;
    return true;
}

// orig: (host) (dualsense.h)
void device_close_into(Device& d) {
    if (d.h != INVALID_HANDLE_VALUE) {
        if (d.pending) {
            DWORD done = 0;
            if (!GetOverlappedResult(d.h, &d.ov, &done, FALSE) && GetLastError() == ERROR_IO_INCOMPLETE) CancelIo(d.h);
            GetOverlappedResult(d.h, &d.ov, &done, TRUE);
        }
        CloseHandle(d.h);
        if (d.ov.hEvent != nullptr) CloseHandle(d.ov.hEvent);
    }
    d.h = INVALID_HANDLE_VALUE;
    d.ov = OVERLAPPED{};
    d.pending = false;
    if (d.fake != nullptr) std::fclose(d.fake);
    d.fake = nullptr;
    d.written = false;
}

#else
// orig: (host) (dualsense.h): none elsewhere
static bool device_open_into(Device&, const std::string&, int) { return false; }
// orig: (host) (dualsense.h)
static bool device_write_into(Device&, const State&, bool) { return false; }
// orig: (host) (dualsense.h)
static void device_close_into(Device&) {}
#endif

// orig: (host) (dualsense.h): the rumble's pad
bool open(const std::string& guid) { return device_open_into(g_dev, guid, 0); }
// orig: (host) (dualsense.h)
bool write(const State& s, bool now) { return device_write_into(g_dev, s, now); }
// orig: (host) (dualsense.h)
void close() { device_close_into(g_dev); }

// orig: (host) (dualsense.h): a pad's own device
Device* device_open(const std::string& guid, int nth) {
    Device* d = new Device;
    if (!device_open_into(*d, guid, nth)) {
        delete d;
        return nullptr;
    }
    return d;
}
// orig: (host) (dualsense.h)
bool device_write(Device* d, const State& s, bool now) { return d != nullptr && device_write_into(*d, s, now); }
// orig: (host) (dualsense.h)
void device_close(Device* d) {
    if (d == nullptr) return;
    device_close_into(*d);
    delete d;
}

// orig: (host) (dualsense.h)
void device_neutral(const Device* d, uint8_t& r, uint8_t& g, uint8_t& b) {
    r = d->neutral[0];
    g = d->neutral[1];
    b = d->neutral[2];
}

// orig: (host) (dualsense.h)
bool device_open_still(const Device* d) {
    [[maybe_unused]] const Device& v = d != nullptr ? *d : g_dev;
#if defined(__linux__) && !defined(__ANDROID__)
    return v.fake != nullptr || v.fd >= 0;
#elif defined(_WIN32)
    return v.fake != nullptr || v.h != INVALID_HANDLE_VALUE;
#else
    return false;
#endif
}

#if !defined(_WIN32)
// orig: (host) (dualsense.h): Windows only
bool input_poll(const std::string&, Input&) { return false; }
// orig: (host) (dualsense.h)
void input_close() {}
#endif

}  // namespace rac::dualsense

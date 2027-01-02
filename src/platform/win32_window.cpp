#ifdef _WIN32

#include "win32_window.h"

#include <commdlg.h>
#include <dwmapi.h>
#include <imm.h>
#include <shellapi.h>
#include <ole2.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <atomic>
#include <windowsx.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

namespace prismaui {

namespace {

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

Modifiers read_modifiers() {
    Modifiers m{};
    m.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    m.ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    m.alt   = (GetKeyState(VK_MENU) & 0x8000) != 0;
    m.super = ((GetKeyState(VK_LWIN) & 0x8000) != 0) || ((GetKeyState(VK_RWIN) & 0x8000) != 0);
    return m;
}

std::string wide_to_utf8(const wchar_t* ws, int wlen = -1) {
    if (!ws || wlen == 0) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, ws, wlen, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    if (wlen == -1 && len > 0) --len; // exclude NUL terminator
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, wlen, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring build_win32_filter(const std::vector<FileFilter>& filters) {
    std::wstring out;
    for (const auto& f : filters) {
        out += utf8_to_wide(f.label);
        out.push_back(L'\0');
        out += utf8_to_wide(f.extensions);
        out.push_back(L'\0');
    }
    if (out.empty()) {
        out = std::wstring(L"All Files\0*.*\0", 14);
    }
    out.push_back(L'\0');
    return out;
}


HGLOBAL clone_hglobal(HGLOBAL src) {
    if (!src) return nullptr;
    const SIZE_T sz = GlobalSize(src);
    if (sz == 0) return nullptr;
    const void* src_ptr = GlobalLock(src);
    if (!src_ptr) return nullptr;
    HGLOBAL dst = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (dst) {
        void* dst_ptr = GlobalLock(dst);
        if (dst_ptr) {
            std::memcpy(dst_ptr, src_ptr, sz);
            GlobalUnlock(dst);
        } else {
            GlobalFree(dst);
            dst = nullptr;
        }
    }
    GlobalUnlock(src);
    return dst;
}

HGLOBAL build_cf_hdrop_global(const std::vector<std::string>& utf8_paths) {
    std::vector<wchar_t> wide_blob;
    for (const auto& p : utf8_paths) {
        if (p.empty()) continue;
        std::wstring wp = utf8_to_wide(p);
        for (wchar_t& ch : wp) {
            if (ch == L'/') ch = L'\\';
        }
        if (!wp.empty()) {
            wide_blob.insert(wide_blob.end(), wp.begin(), wp.end());
            wide_blob.push_back(L'\0');
        }
    }
    if (wide_blob.empty()) return nullptr;
    wide_blob.push_back(L'\0'); // Double NUL terminator required by DROPFILES

    const SIZE_T payload_bytes = wide_blob.size() * sizeof(wchar_t);
    const SIZE_T total_bytes = sizeof(DROPFILES) + payload_bytes;
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, total_bytes);
    if (!hg) return nullptr;
    auto* base = static_cast<uint8_t*>(GlobalLock(hg));
    if (!base) {
        GlobalFree(hg);
        return nullptr;
    }
    auto* df = reinterpret_cast<DROPFILES*>(base);
    df->pFiles = static_cast<DWORD>(sizeof(DROPFILES));
    df->fWide = TRUE;
    std::memcpy(base + sizeof(DROPFILES), wide_blob.data(), payload_bytes);
    GlobalUnlock(hg);
    return hg;
}

class PrismaFileEnumFormatEtc final : public IEnumFORMATETC {
public:
    explicit PrismaFileEnumFormatEtc(const FORMATETC& fmt, ULONG idx = 0)
        : fmt_(fmt), index_(idx) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IEnumFORMATETC) {
            *ppv = static_cast<IEnumFORMATETC*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Next(ULONG celt, FORMATETC* rgelt, ULONG* pceltFetched) override {
        if (!rgelt) return E_POINTER;
        if (celt == 0) {
            if (pceltFetched) *pceltFetched = 0;
            return S_OK;
        }
        if (index_ == 0) {
            rgelt[0] = fmt_;
            index_ = 1;
            if (pceltFetched) *pceltFetched = 1;
            return (celt == 1) ? S_OK : S_FALSE;
        }
        if (pceltFetched) *pceltFetched = 0;
        return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG celt) override {
        if (celt == 0) return S_OK;
        if (index_ == 0 && celt == 1) {
            index_ = 1;
            return S_OK;
        }
        index_ = 1;
        return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override {
        index_ = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Clone(IEnumFORMATETC** ppenum) override {
        if (!ppenum) return E_POINTER;
        *ppenum = new PrismaFileEnumFormatEtc(fmt_, index_);
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    FORMATETC fmt_{};
    ULONG index_ = 0;
};

class PrismaFileDataObject final : public IDataObject {
public:
    explicit PrismaFileDataObject(HGLOBAL hdrop_data) : hdrop_(hdrop_data) {
        fmt_.cfFormat = CF_HDROP;
        fmt_.ptd = nullptr;
        fmt_.dwAspect = DVASPECT_CONTENT;
        fmt_.lindex = -1;
        fmt_.tymed = TYMED_HGLOBAL;
    }
    ~PrismaFileDataObject() {
        if (hdrop_) GlobalFree(hdrop_);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDataObject) {
            *ppv = static_cast<IDataObject*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --refs_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* pFmt, STGMEDIUM* pMed) override {
        if (!pFmt || !pMed) return E_POINTER;
        const HRESULT q = QueryGetData(pFmt);
        if (FAILED(q)) return q;
        HGLOBAL copy = clone_hglobal(hdrop_);
        if (!copy) return E_OUTOFMEMORY;
        std::memset(pMed, 0, sizeof(STGMEDIUM));
        pMed->tymed = TYMED_HGLOBAL;
        pMed->hGlobal = copy;
        pMed->pUnkForRelease = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* pFmt) override {
        if (!pFmt) return E_POINTER;
        if (pFmt->cfFormat != CF_HDROP) return DV_E_FORMATETC;
        if (pFmt->dwAspect != DVASPECT_CONTENT) return DV_E_DVASPECT;
        if ((pFmt->tymed & TYMED_HGLOBAL) == 0) return DV_E_TYMED;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* pOut) override {
        if (!pOut) return E_POINTER;
        pOut->ptd = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD dwDirection, IEnumFORMATETC** ppenum) override {
        if (!ppenum) return E_POINTER;
        if (dwDirection == DATADIR_GET) {
            *ppenum = new PrismaFileEnumFormatEtc(fmt_);
            return S_OK;
        }
        *ppenum = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }

private:
    std::atomic<ULONG> refs_{1};
    HGLOBAL hdrop_ = nullptr;
    FORMATETC fmt_{};
};

class PrismaFileDropSource final : public IDropSource {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDropSource) {
            *ppv = static_cast<IDropSource*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL fEscapePressed, DWORD grfKeyState) override {
        if (fEscapePressed) return DRAGDROP_S_CANCEL;
        if ((grfKeyState & (MK_LBUTTON | MK_RBUTTON)) == 0) return DRAGDROP_S_DROP;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override {
        return DRAGDROP_S_USEDEFAULTCURSORS;
    }

private:
    std::atomic<ULONG> refs_{1};
};

constexpr UINT_PTR kAnimTimerId = 1;
constexpr UINT kMsgWakeLoop = WM_APP + 1;
constexpr UINT kWT_DEFBASE = 0x7FF0u;
constexpr UINT kWT_PACKET_OFFSET = 0u;
constexpr UINT kWT_CTXUPDATE_OFFSET = 2u;
constexpr UINT kWT_PROXIMITY_OFFSET = 5u;
constexpr UINT kMsgDpiChangedAfterParent = 0x02E3u;

HINSTANCE owning_module_hinstance() noexcept {
    HINSTANCE hinst = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&owning_module_hinstance),
            &hinst) && hinst) {
        return hinst;
    }
    return GetModuleHandleW(nullptr);
}

std::wstring module_scoped_class_name(const wchar_t* prefix, HINSTANCE hinst) {
    wchar_t buf[96]{};
    swprintf_s(buf, L"%ls_%p", prefix, static_cast<const void*>(hinst));
    return std::wstring(buf);
}

bool open_clipboard_with_retry(HWND hwnd) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (OpenClipboard(hwnd)) return true;
        Sleep(2);
    }
    return false;
}

uint8_t extract_bitfield_channel(uint32_t pixel, uint32_t mask) noexcept {
    if (mask == 0u) return 0u;
    unsigned shift = 0u;
    uint32_t m = mask;
    while ((m & 1u) == 0u) {
        m >>= 1u;
        ++shift;
    }
    const uint32_t val = (pixel & mask) >> shift;
    if (m == 0xFFu) return static_cast<uint8_t>(val);
    return static_cast<uint8_t>((val * 255u + (m >> 1u)) / m);
}

using PFN_GetDpiForMonitor = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);

float query_monitor_dpi_scale(HMONITOR hmon) {
    if (!hmon) return 1.0f;
    static HMODULE shcore = LoadLibraryW(L"shcore.dll");
    static auto pGetDpiForMonitor = shcore
        ? reinterpret_cast<PFN_GetDpiForMonitor>(reinterpret_cast<void*>(GetProcAddress(shcore, "GetDpiForMonitor")))
        : nullptr;
    if (pGetDpiForMonitor) {
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(pGetDpiForMonitor(hmon, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx > 0) {
            return std::max(1.0f, static_cast<float>(dx) / 96.0f);
        }
    }
    return 1.0f;
}
constexpr UINT kWTI_DEFSYSCTX = 4u;
constexpr UINT kWTI_DEVICES = 100u;
constexpr UINT kDVC_NPRESSURE = 15u;
constexpr UINT kDVC_TPRESSURE = 16u;
constexpr UINT kDVC_ORIENTATION = 17u;
constexpr UINT kCXO_SYSTEM = 0x0001u;
constexpr UINT kCXO_MESSAGES = 0x0004u;
constexpr DWORD kPK_STATUS = 0x0002u;
constexpr DWORD kPK_TIME = 0x0004u;
constexpr DWORD kPK_BUTTONS = 0x0040u;
constexpr DWORD kPK_X = 0x0080u;
constexpr DWORD kPK_Y = 0x0100u;
constexpr DWORD kPK_NORMAL_PRESSURE = 0x0400u;
constexpr DWORD kPK_TANGENT_PRESSURE = 0x0800u;
constexpr DWORD kPK_ORIENTATION = 0x1000u;
constexpr UINT kTPS_INVERT = 0x0010u;
#ifndef WM_POINTERLEAVE
#define WM_POINTERLEAVE 0x024Au
#endif

using HCTX = HANDLE;
using WTPKT = DWORD;
using FIX32 = DWORD;

struct WtAxis {
    LONG axMin;
    LONG axMax;
    UINT axUnits;
    FIX32 axResolution;
};

struct WtLogContextW {
    WCHAR lcName[40];
    UINT lcOptions;
    UINT lcStatus;
    UINT lcLocks;
    UINT lcMsgBase;
    UINT lcDevice;
    UINT lcPktRate;
    WTPKT lcPktData;
    WTPKT lcPktMode;
    WTPKT lcMoveMask;
    DWORD lcBtnDnMask;
    DWORD lcBtnUpMask;
    LONG lcInOrgX;
    LONG lcInOrgY;
    LONG lcInOrgZ;
    LONG lcInExtX;
    LONG lcInExtY;
    LONG lcInExtZ;
    LONG lcOutOrgX;
    LONG lcOutOrgY;
    LONG lcOutOrgZ;
    LONG lcOutExtX;
    LONG lcOutExtY;
    LONG lcOutExtZ;
    FIX32 lcSensX;
    FIX32 lcSensY;
    FIX32 lcSensZ;
    BOOL lcSysMode;
    int lcSysOrgX;
    int lcSysOrgY;
    int lcSysExtX;
    int lcSysExtY;
    FIX32 lcSysSensX;
    FIX32 lcSysSensY;
};

struct WtOrientation {
    int orAzimuth;
    int orAltitude;
    int orTwist;
};

struct WtPacket {
    UINT pkStatus;
    DWORD pkTime;
    DWORD pkButtons;
    LONG pkX;
    LONG pkY;
    LONG pkNormalPressure;
    LONG pkTangentPressure;
    WtOrientation pkOrientation;
};

using PFN_WTInfoW = UINT(WINAPI*)(UINT, UINT, LPVOID);
using PFN_WTOpenW = HCTX(WINAPI*)(HWND, WtLogContextW*, BOOL);
using PFN_WTGetW = BOOL(WINAPI*)(HCTX, WtLogContextW*);
using PFN_WTClose = BOOL(WINAPI*)(HCTX);
using PFN_WTPacketsGet = int(WINAPI*)(HCTX, int, LPVOID);
using PFN_WTQueueSizeSet = BOOL(WINAPI*)(HCTX, int);
using PFN_WTEnable = BOOL(WINAPI*)(HCTX, BOOL);
using PFN_WTOverlap = BOOL(WINAPI*)(HCTX, BOOL);

using PFN_GetPointerType = BOOL(WINAPI*)(UINT32, POINTER_INPUT_TYPE*);
using PFN_GetPointerPenInfo = BOOL(WINAPI*)(UINT32, POINTER_PEN_INFO*);
using PFN_GetPointerPenInfoHistory = BOOL(WINAPI*)(UINT32, UINT32*, POINTER_PEN_INFO*);
using PFN_GetPointerTouchInfo = BOOL(WINAPI*)(UINT32, POINTER_TOUCH_INFO*);

uint64_t monotonic_now_us() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

uint64_t qpc_to_microseconds(UINT64 qpc_ticks) {
    if (qpc_ticks == 0) return monotonic_now_us();
    LARGE_INTEGER freq{};
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) {
        return monotonic_now_us();
    }
    const uint64_t f = static_cast<uint64_t>(freq.QuadPart);
    const uint64_t sec = qpc_ticks / f;
    const uint64_t rem = qpc_ticks % f;
    return sec * 1000000ull + (rem * 1000000ull) / f;
}

bool is_synthetic_pen_or_touch_mouse() {
    return is_win32_synthetic_pen_or_touch_extra_info(
        static_cast<uint64_t>(static_cast<uintptr_t>(GetMessageExtraInfo())));
}

std::wstring ensure_window_class(HINSTANCE hinst, WNDPROC proc) {
    std::wstring cls = module_scoped_class_name(L"PrismaUIWindowClass", hinst);
    WNDCLASSEXW existing{};
    if (GetClassInfoExW(hinst, cls.c_str(), &existing)) {
        return cls;
    }
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS | CS_OWNDC;
    wc.lpfnWndProc = proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = cls.c_str();
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return {};
    }
    return cls;
}

} // namespace

struct Win32Window::WinTabState {
    HMODULE dll = nullptr;
    HCTX ctx = nullptr;
    PFN_WTInfoW WTInfoW = nullptr;
    PFN_WTOpenW WTOpenW = nullptr;
    PFN_WTGetW WTGetW = nullptr;
    PFN_WTClose WTClose = nullptr;
    PFN_WTPacketsGet WTPacketsGet = nullptr;
    PFN_WTQueueSizeSet WTQueueSizeSet = nullptr;
    PFN_WTEnable WTEnable = nullptr;
    PFN_WTOverlap WTOverlap = nullptr;
    UINT msg_base = kWT_DEFBASE;
    WTPKT active_pkt_data = 0;
    size_t packet_stride_bytes = 0;
    LONG min_pressure = 0;
    LONG max_pressure = 1024;
    bool has_pressure_axis = false;
    LONG min_tangent_pressure = 0;
    LONG max_tangent_pressure = 0;
    bool has_tangent_pressure = false;
    bool has_orientation = false;
    float azimuth_scale_deg = 0.1f;
    float altitude_scale_deg = 0.1f;
    float twist_scale_deg = 0.1f;
    LONG in_org_x = 0;
    LONG in_org_y = 0;
    LONG in_ext_x = 1;
    LONG in_ext_y = 1;
    int sys_org_x = 0;
    int sys_org_y = 0;
    int sys_ext_x = 1;
    int sys_ext_y = 1;

    ~WinTabState() {
        if (ctx && WTClose) {
            WTClose(ctx);
            ctx = nullptr;
        }
        if (dll) {
            FreeLibrary(dll);
            dll = nullptr;
        }
    }

    void refresh_extents() {
        if (!ctx) return;
        WtLogContextW lc{};
        if (WTGetW && WTGetW(ctx, &lc)) {
            in_org_x = lc.lcInOrgX;
            in_org_y = lc.lcInOrgY;
            in_ext_x = (lc.lcInExtX != 0) ? lc.lcInExtX : 1;
            in_ext_y = (lc.lcInExtY != 0) ? lc.lcInExtY : 1;
            sys_org_x = (lc.lcSysExtX != 0) ? lc.lcSysOrgX : GetSystemMetrics(SM_XVIRTUALSCREEN);
            sys_org_y = (lc.lcSysExtY != 0) ? lc.lcSysOrgY : GetSystemMetrics(SM_YVIRTUALSCREEN);
            sys_ext_x = (lc.lcSysExtX != 0) ? lc.lcSysExtX : GetSystemMetrics(SM_CXVIRTUALSCREEN);
            sys_ext_y = (lc.lcSysExtY != 0) ? lc.lcSysExtY : GetSystemMetrics(SM_CYVIRTUALSCREEN);
        } else {
            sys_org_x = GetSystemMetrics(SM_XVIRTUALSCREEN);
            sys_org_y = GetSystemMetrics(SM_YVIRTUALSCREEN);
            sys_ext_x = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
            sys_ext_y = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
        }
    }

    bool open(HWND hwnd) {
        dll = LoadLibraryW(L"wintab32.dll");
        if (!dll) return false;
        WTInfoW = reinterpret_cast<PFN_WTInfoW>(reinterpret_cast<void*>(GetProcAddress(dll, "WTInfoW")));
        WTOpenW = reinterpret_cast<PFN_WTOpenW>(reinterpret_cast<void*>(GetProcAddress(dll, "WTOpenW")));
        WTGetW = reinterpret_cast<PFN_WTGetW>(reinterpret_cast<void*>(GetProcAddress(dll, "WTGetW")));
        WTClose = reinterpret_cast<PFN_WTClose>(reinterpret_cast<void*>(GetProcAddress(dll, "WTClose")));
        WTPacketsGet = reinterpret_cast<PFN_WTPacketsGet>(reinterpret_cast<void*>(GetProcAddress(dll, "WTPacketsGet")));
        WTQueueSizeSet = reinterpret_cast<PFN_WTQueueSizeSet>(reinterpret_cast<void*>(GetProcAddress(dll, "WTQueueSizeSet")));
        WTEnable = reinterpret_cast<PFN_WTEnable>(reinterpret_cast<void*>(GetProcAddress(dll, "WTEnable")));
        WTOverlap = reinterpret_cast<PFN_WTOverlap>(reinterpret_cast<void*>(GetProcAddress(dll, "WTOverlap")));
        if (!WTInfoW || !WTOpenW || !WTClose || !WTPacketsGet) return false;

        WtLogContextW lc{};
        if (!WTInfoW(kWTI_DEFSYSCTX, 0, &lc)) return false;

        in_org_x = lc.lcInOrgX;
        in_org_y = lc.lcInOrgY;
        in_ext_x = (lc.lcInExtX != 0) ? lc.lcInExtX : 1;
        in_ext_y = (lc.lcInExtY != 0) ? lc.lcInExtY : 1;

        sys_org_x = (lc.lcSysExtX != 0) ? lc.lcSysOrgX : GetSystemMetrics(SM_XVIRTUALSCREEN);
        sys_org_y = (lc.lcSysExtY != 0) ? lc.lcSysOrgY : GetSystemMetrics(SM_YVIRTUALSCREEN);
        sys_ext_x = (lc.lcSysExtX != 0) ? lc.lcSysExtX : GetSystemMetrics(SM_CXVIRTUALSCREEN);
        sys_ext_y = (lc.lcSysExtY != 0) ? lc.lcSysExtY : GetSystemMetrics(SM_CYVIRTUALSCREEN);

        const UINT dev_category = kWTI_DEVICES + ((lc.lcDevice != static_cast<UINT>(-1)) ? lc.lcDevice : 0u);
        lc.lcMsgBase = kWT_DEFBASE;
        lc.lcOptions |= kCXO_SYSTEM | kCXO_MESSAGES;
        // Request only axes actually advertised by the driver so packet stride never mismatches.
        WTPKT wanted = kPK_STATUS | kPK_TIME | kPK_BUTTONS | kPK_X | kPK_Y;
        WtAxis pressure_axis{};
        if (WTInfoW(dev_category, kDVC_NPRESSURE, &pressure_axis) && pressure_axis.axMax > pressure_axis.axMin) {
            min_pressure = pressure_axis.axMin;
            max_pressure = pressure_axis.axMax;
            has_pressure_axis = true;
            wanted |= kPK_NORMAL_PRESSURE;
        }
        WtAxis tangent_axis{};
        if (WTInfoW(dev_category, kDVC_TPRESSURE, &tangent_axis) && tangent_axis.axMax > tangent_axis.axMin) {
            min_tangent_pressure = tangent_axis.axMin;
            max_tangent_pressure = tangent_axis.axMax;
            has_tangent_pressure = true;
            wanted |= kPK_TANGENT_PRESSURE;
        }
        WtAxis orient_axes[3]{};
        if (WTInfoW(dev_category, kDVC_ORIENTATION, orient_axes) &&
            orient_axes[0].axMax > 0 && orient_axes[1].axMax > 0) {
            has_orientation = true;
            azimuth_scale_deg = 360.0f / static_cast<float>(orient_axes[0].axMax);
            altitude_scale_deg = 90.0f / static_cast<float>(orient_axes[1].axMax);
            if (orient_axes[2].axMax > 0) {
                twist_scale_deg = 360.0f / static_cast<float>(orient_axes[2].axMax);
            }
            wanted |= kPK_ORIENTATION;
        }

        lc.lcPktData = wanted;
        lc.lcPktMode = 0;
        lc.lcMoveMask = lc.lcPktData;
        lc.lcBtnUpMask = lc.lcBtnDnMask;

        // Keep full native tablet resolution in output extents; map to virtual screen in float
        // so Y is never inverted offscreen and sub-pixel stylus precision is preserved.
        lc.lcOutOrgX = lc.lcInOrgX;
        lc.lcOutOrgY = lc.lcInOrgY;
        lc.lcOutExtX = lc.lcInExtX;
        lc.lcOutExtY = lc.lcInExtY;

        ctx = WTOpenW(hwnd, &lc, TRUE);
        if (!ctx) return false;
        if (WTGetW) {
            WtLogContextW confirmed{};
            if (WTGetW(ctx, &confirmed)) {
                lc = confirmed;
            }
        }
        active_pkt_data = lc.lcPktData;
        packet_stride_bytes = compute_wintab_packet_stride(static_cast<uint32_t>(active_pkt_data));
        if (packet_stride_bytes == 0) {
            WTClose(ctx);
            ctx = nullptr;
            return false;
        }
        msg_base = (lc.lcMsgBase != 0) ? lc.lcMsgBase : kWT_DEFBASE;
        if (WTQueueSizeSet) {
            for (int q = 128; q >= 16; q /= 2) {
                if (WTQueueSizeSet(ctx, q)) break;
            }
        }
        return true;
    }
};

Win32Window::Win32Window() = default;

Win32Window::~Win32Window() {
    set_pointer_lock(false);
    wintab_.reset();
    if (zoom_in_cursor_) {
        DestroyCursor(zoom_in_cursor_);
        zoom_in_cursor_ = nullptr;
    }
    if (zoom_out_cursor_) {
        DestroyCursor(zoom_out_cursor_);
        zoom_out_cursor_ = nullptr;
    }
    if (owned_icon_) {
        DestroyIcon(owned_icon_);
        owned_icon_ = nullptr;
    }
    if (hwnd_) {
        HWND doomed = hwnd_;
        hwnd_ = nullptr;
        open_ = false;
        if (timer_active_) {
            KillTimer(doomed, kAnimTimerId);
            timer_active_ = false;
        }
        if (IsWindow(doomed)) {
            SetWindowLongPtrW(doomed, GWLP_USERDATA, 0);
            DestroyWindow(doomed);
        }
    }
}

void Win32Window::set_title(std::string_view title) {
    if (!hwnd_) return;
    std::wstring w = utf8_to_wide(std::string(title));
    SetWindowTextW(hwnd_, w.c_str());
}

void Win32Window::set_min_size(int min_dip_w, int min_dip_h) {
    min_dip_w_ = std::max(0, min_dip_w);
    min_dip_h_ = std::max(0, min_dip_h);
}

void Win32Window::set_max_size(int max_dip_w, int max_dip_h) {
    max_dip_w_ = std::max(0, max_dip_w);
    max_dip_h_ = std::max(0, max_dip_h);
}

bool Win32Window::is_maximized() const {
    return hwnd_ ? (IsZoomed(hwnd_) != FALSE) : false;
}

void Win32Window::set_window_icon_rgba8(int width, int height, const uint8_t* rgba8) {
    if (!hwnd_ || !rgba8 || width <= 0 || height <= 0) return;

    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = width;
    bi.bV5Height = -height; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask  = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;

    HDC screen_dc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP color_bmp = CreateDIBSection(screen_dc, reinterpret_cast<BITMAPINFO*>(&bi),
                                         DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen_dc);
    if (!color_bmp || !bits) {
        if (color_bmp) DeleteObject(color_bmp);
        return;
    }

    auto* dst = static_cast<uint8_t*>(bits);
    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    for (size_t i = 0; i < count; ++i) {
        dst[i * 4 + 0] = rgba8[i * 4 + 2]; // B
        dst[i * 4 + 1] = rgba8[i * 4 + 1]; // G
        dst[i * 4 + 2] = rgba8[i * 4 + 0]; // R
        dst[i * 4 + 3] = rgba8[i * 4 + 3]; // A
    }

    const size_t mask_stride = (static_cast<size_t>(width) + 15u) / 16u * 2u;
    std::vector<uint8_t> mask_bits(mask_stride * static_cast<size_t>(height), 0u);
    HBITMAP mask_bmp = CreateBitmap(width, height, 1, 1, mask_bits.data());
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = mask_bmp;
    ii.hbmColor = color_bmp;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color_bmp);
    if (mask_bmp) DeleteObject(mask_bmp);

    if (icon) {
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
        if (owned_icon_) DestroyIcon(owned_icon_);
        owned_icon_ = icon;
    }
}

void Win32Window::set_text_input_rect(Rect cursor_dip) {
    ime_cursor_rect_ = cursor_dip;
    apply_ime_rect();
}

void Win32Window::apply_ime_rect() {
    if (!hwnd_) return;
    HIMC himc = ImmGetContext(hwnd_);
    if (!himc) return;
    const LONG px_x = static_cast<LONG>(std::lround(ime_cursor_rect_.x * dpi_scale_));
    const LONG px_y = static_cast<LONG>(std::lround(ime_cursor_rect_.y * dpi_scale_));
    const LONG px_h = std::max<LONG>(1, static_cast<LONG>(std::lround(ime_cursor_rect_.h * dpi_scale_)));

    COMPOSITIONFORM cf{};
    cf.dwStyle = CFS_POINT;
    cf.ptCurrentPos = {px_x, px_y};
    ImmSetCompositionWindow(himc, &cf);

    CANDIDATEFORM cand{};
    cand.dwIndex = 0;
    cand.dwStyle = CFS_EXCLUDE;
    cand.ptCurrentPos = {px_x, px_y + px_h};
    cand.rcArea = {px_x, px_y, px_x + 2, px_y + px_h};
    ImmSetCandidateWindow(himc, &cand);

    ImmReleaseContext(hwnd_, himc);
}

bool Win32Window::is_wintab_context_active() const noexcept {
    return wintab_ != nullptr && wintab_->ctx != nullptr;
}

void Win32Window::set_tablet_backend(TabletBackendMode mode) {
    tablet_backend_ = mode;
    wintab_enabled_ = (mode != TabletBackendMode::WindowsInk);
    if (!wintab_enabled_) {
        wintab_.reset();
        wintab_in_proximity_ = false;
        wintab_coalescer_.reset();
        return;
    }
    if (hwnd_ && !wintab_) {
        auto wt = std::make_unique<WinTabState>();
        if (wt->open(hwnd_)) {
            wintab_ = std::move(wt);
        } else if (mode == TabletBackendMode::Auto) {
            // Fall back cleanly to Windows Ink WM_POINTER when wintab32.dll or hardware context is absent.
            wintab_enabled_ = false;
        }
    }
}

void Win32Window::set_wintab_enabled(bool enabled) {
    set_tablet_backend(enabled ? TabletBackendMode::WinTab : TabletBackendMode::WindowsInk);
}

namespace {

constexpr wchar_t kChildViewportClassName[] = L"PrismaUIChildViewport";

LRESULT CALLBACK child_viewport_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    // Suppress background erase so an external DXGI/Vulkan swapchain bound to this child HWND
    // does not flash the GDI brush color during synchronous live window resizing.
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

std::wstring ensure_child_viewport_class(HINSTANCE hinst) {
    std::wstring cls = module_scoped_class_name(L"PrismaUIChildViewport", hinst);
    WNDCLASSEXW existing{};
    if (GetClassInfoExW(hinst, cls.c_str(), &existing)) return cls;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &child_viewport_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = cls.c_str();
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return {};
    }
    return cls;
}

} // namespace

void Win32Window::configure_window_style(WindowDecorations decorations, WindowKind kind, bool always_on_top) {
    decorations_ = decorations;
    kind_ = kind;
    always_on_top_ = always_on_top;
}

void Win32Window::configure_window_placement(std::optional<Vec2> initial_pos_px, void* owner_native_handle) {
    initial_pos_px_ = initial_pos_px;
    owner_hwnd_ = static_cast<HWND>(owner_native_handle);
}

bool Win32Window::create_toplevel(const std::string& title, int dip_w, int dip_h, PlatformWindowCallbacks cbs) {
    cbs_ = std::move(cbs);
    is_child_ = false;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HINSTANCE hinst = owning_module_hinstance();
    std::wstring win_cls = ensure_window_class(hinst, &Win32Window::static_wnd_proc);
    if (win_cls.empty()) return false;

    DWORD style = WS_OVERLAPPEDWINDOW;
    DWORD ex_style = always_on_top_ ? WS_EX_TOPMOST : 0;
    if (kind_ == WindowKind::FloatingUtility) {
        ex_style |= WS_EX_TOOLWINDOW;
    } else if (kind_ == WindowKind::PopUp) {
        style = WS_POPUP;
        ex_style |= WS_EX_TOOLWINDOW;
    }

    UINT dpi = GetDpiForSystem();
    if (initial_pos_px_.has_value()) {
        POINT pt{static_cast<LONG>(std::lround(initial_pos_px_->x)),
                 static_cast<LONG>(std::lround(initial_pos_px_->y))};
        HMONITOR hmon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        float mscale = query_monitor_dpi_scale(hmon);
        dpi = static_cast<UINT>(std::lround(mscale * 96.0f));
    }
    dpi_scale_ = std::max(1.0f, static_cast<float>(dpi) / 96.0f);
    RECT wr{0, 0, static_cast<LONG>(std::lround(dip_w * dpi_scale_)),
            static_cast<LONG>(std::lround(dip_h * dpi_scale_))};
    if (decorations_ == WindowDecorations::ServerSide && style != WS_POPUP) {
        AdjustWindowRectExForDpi(&wr, style, FALSE, ex_style, dpi);
    }

    const int init_x = initial_pos_px_.has_value() ? static_cast<int>(std::lround(initial_pos_px_->x)) : CW_USEDEFAULT;
    const int init_y = initial_pos_px_.has_value() ? static_cast<int>(std::lround(initial_pos_px_->y)) : CW_USEDEFAULT;
    // Passing `owner_hwnd_` without `WS_CHILD` creates an owned top-level HWND so floating tool palettes
    // stay stacked above the studio window and minimize with it without creating separate taskbar items.
    const HWND owner_for_toplevel = (owner_hwnd_ && IsWindow(owner_hwnd_)) ? owner_hwnd_ : nullptr;
    std::wstring wtitle = utf8_to_wide(title);
    hwnd_ = CreateWindowExW(
        ex_style, win_cls.c_str(), wtitle.c_str(),
        style,
        init_x, init_y,
        wr.right - wr.left, wr.bottom - wr.top,
        owner_for_toplevel, nullptr, hinst, this);
    if (!hwnd_) return false;

    const UINT actual_dpi = GetDpiForWindow(hwnd_);
    if (actual_dpi > 0 && actual_dpi != dpi) {
        dpi_scale_ = std::max(1.0f, static_cast<float>(actual_dpi) / 96.0f);
        RECT wr2{0, 0, static_cast<LONG>(std::lround(dip_w * dpi_scale_)),
                 static_cast<LONG>(std::lround(dip_h * dpi_scale_))};
        if (decorations_ == WindowDecorations::ServerSide && style != WS_POPUP) {
            AdjustWindowRectExForDpi(&wr2, style, FALSE, ex_style, actual_dpi);
        }
        SetWindowPos(hwnd_, nullptr, 0, 0, wr2.right - wr2.left, wr2.bottom - wr2.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    if (decorations_ == WindowDecorations::ClientSide && style != WS_POPUP) {
        // Extend 1px into client area so DWM keeps native window drop shadow & Win11 rounded corners
        const MARGINS margins{0, 0, 1, 0};
        DwmExtendFrameIntoClientArea(hwnd_, &margins);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    DragAcceptFiles(hwnd_, TRUE);

    RECT cr{};
    GetClientRect(hwnd_, &cr);
    phys_w_ = std::max(1, static_cast<int>(cr.right - cr.left));
    phys_h_ = std::max(1, static_cast<int>(cr.bottom - cr.top));
    open_ = true;
    if (wintab_enabled_) set_tablet_backend(tablet_backend_);
    return true;
}

bool Win32Window::create_embedded(void* native_parent, int dip_w, int dip_h, PlatformWindowCallbacks cbs) {
    HWND parent = static_cast<HWND>(native_parent);
    if (!parent) return false;
    cbs_ = std::move(cbs);
    is_child_ = true;

    HINSTANCE hinst = owning_module_hinstance();
    std::wstring win_cls = ensure_window_class(hinst, &Win32Window::static_wnd_proc);
    if (win_cls.empty()) return false;

    UINT dpi = GetDpiForWindow(parent);
    if (dpi == 0) dpi = 96;
    dpi_scale_ = std::max(1.0f, static_cast<float>(dpi) / 96.0f);
    int pw = std::max(1, static_cast<int>(std::lround(dip_w * dpi_scale_)));
    int ph = std::max(1, static_cast<int>(std::lround(dip_h * dpi_scale_)));

    hwnd_ = CreateWindowExW(
        0, win_cls.c_str(), L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
        0, 0, pw, ph,
        parent, nullptr, hinst, this);
    if (!hwnd_) return false;

    phys_w_ = pw;
    phys_h_ = ph;
    open_ = true;
    if (wintab_enabled_) set_tablet_backend(tablet_backend_);
    return true;
}

void Win32Window::set_bounds(int dip_w, int dip_h) {
    if (!hwnd_) return;
    RECT wr{0, 0, std::max<LONG>(1, static_cast<LONG>(std::lround(dip_w * dpi_scale_))),
            std::max<LONG>(1, static_cast<LONG>(std::lround(dip_h * dpi_scale_)))};
    if (!is_child_ && decorations_ == WindowDecorations::ServerSide && kind_ != WindowKind::PopUp) {
        const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
        const DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
        const UINT dpi = GetDpiForWindow(hwnd_);
        AdjustWindowRectExForDpi(&wr, style, FALSE, ex_style, dpi > 0 ? dpi : 96u);
    }
    SetWindowPos(hwnd_, nullptr, 0, 0, wr.right - wr.left, wr.bottom - wr.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void Win32Window::set_animation_timer(bool active) {
    if (!hwnd_ || timer_active_ == active) return;
    timer_active_ = active;
    if (active) {
        SetTimer(hwnd_, kAnimTimerId, 8, nullptr);
    } else {
        KillTimer(hwnd_, kAnimTimerId);
    }
}

Rect Win32Window::outer_bounds_px() const {
    if (!hwnd_) return {0.0f, 0.0f, static_cast<float>(phys_w_), static_cast<float>(phys_h_)};
    RECT r{};
    if (!GetWindowRect(hwnd_, &r)) return {};
    return {
        static_cast<float>(r.left),
        static_cast<float>(r.top),
        static_cast<float>(std::max<LONG>(0, r.right - r.left)),
        static_cast<float>(std::max<LONG>(0, r.bottom - r.top))
    };
}

void Win32Window::set_outer_position_px(int screen_x, int screen_y) {
    if (!hwnd_) return;
    SetWindowPos(hwnd_, nullptr, screen_x, screen_y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void Win32Window::bring_to_front() {
    if (!hwnd_) return;
    BringWindowToTop(hwnd_);
    SetForegroundWindow(hwnd_);
}

void* Win32Window::create_child_viewport_surface(Rect bounds_dip) {
    if (!hwnd_) return nullptr;
    HINSTANCE hinst = owning_module_hinstance();
    std::wstring child_cls = ensure_child_viewport_class(hinst);
    if (child_cls.empty()) return nullptr;
    const int x = static_cast<int>(std::lround(bounds_dip.x * dpi_scale_));
    const int y = static_cast<int>(std::lround(bounds_dip.y * dpi_scale_));
    const int w = std::max(1, static_cast<int>(std::lround(bounds_dip.w * dpi_scale_)));
    const int h = std::max(1, static_cast<int>(std::lround(bounds_dip.h * dpi_scale_)));
    HWND child = CreateWindowExW(
        0, child_cls.c_str(), L"",
        WS_CHILD | WS_CLIPSIBLINGS | WS_VISIBLE,
        x, y, w, h,
        hwnd_, nullptr, hinst, nullptr);
    return child;
}

void Win32Window::update_child_viewport_surface(void* child_handle, Rect bounds_dip, bool visible) {
    HWND child = static_cast<HWND>(child_handle);
    if (!child || !IsWindow(child)) return;
    const int x = static_cast<int>(std::lround(bounds_dip.x * dpi_scale_));
    const int y = static_cast<int>(std::lround(bounds_dip.y * dpi_scale_));
    const int w = std::max(1, static_cast<int>(std::lround(bounds_dip.w * dpi_scale_)));
    const int h = std::max(1, static_cast<int>(std::lround(bounds_dip.h * dpi_scale_)));
    UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW);
    SetWindowPos(child, nullptr, x, y, w, h, flags);
}

void Win32Window::destroy_child_viewport_surface(void* child_handle) {
    HWND child = static_cast<HWND>(child_handle);
    if (child && IsWindow(child)) {
        DestroyWindow(child);
    }
}

void Win32Window::show() {
    if (hwnd_) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }
}

void Win32Window::close() {
    if (hwnd_) {
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

void Win32Window::minimize() {
    if (hwnd_ && !is_child_) ShowWindow(hwnd_, SW_MINIMIZE);
}

void Win32Window::toggle_maximize() {
    if (hwnd_ && !is_child_) {
        ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
    }
}

void Win32Window::start_system_move() {
    if (hwnd_ && !is_child_) {
        ReleaseCapture();
        SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    }
}

void Win32Window::set_pointer_lock(bool locked) {
    if (locked && !hwnd_) return;
    if (pointer_locked_ == locked) return;
    pointer_locked_ = locked;
    if (locked) {
        GetCursorPos(&pointer_lock_anchor_screen_);
        RECT cr{};
        GetClientRect(hwnd_, &cr);
        POINT tl{cr.left, cr.top}, br{cr.right, cr.bottom};
        ClientToScreen(hwnd_, &tl);
        ClientToScreen(hwnd_, &br);
        RECT clip_rc{tl.x, tl.y, br.x, br.y};
        ClipCursor(&clip_rc);
        SetCapture(hwnd_);
        if (!cursor_hidden_) {
            ShowCursor(FALSE);
            cursor_hidden_ = true;
        }
    } else {
        ClipCursor(nullptr);
        if (hwnd_ && GetCapture() == hwnd_) {
            releasing_capture_ = true;
            ReleaseCapture();
            releasing_capture_ = false;
        }
        if (hwnd_) {
            SetCursorPos(pointer_lock_anchor_screen_.x, pointer_lock_anchor_screen_.y);
        }
        if (cursor_hidden_) {
            ShowCursor(TRUE);
            cursor_hidden_ = false;
        }
    }
}

std::vector<MonitorInfo> Win32Window::monitors() const {
    struct Ctx { std::vector<MonitorInfo> list; } ctx;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR hmon, HDC, LPRECT, LPARAM lparam) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lparam);
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(hmon, &mi)) {
                MonitorInfo info{};
                info.name = wide_to_utf8(mi.szDevice);
                info.bounds_px = {
                    static_cast<float>(mi.rcMonitor.left),
                    static_cast<float>(mi.rcMonitor.top),
                    static_cast<float>(mi.rcMonitor.right - mi.rcMonitor.left),
                    static_cast<float>(mi.rcMonitor.bottom - mi.rcMonitor.top)
                };
                info.work_area_px = {
                    static_cast<float>(mi.rcWork.left),
                    static_cast<float>(mi.rcWork.top),
                    static_cast<float>(mi.rcWork.right - mi.rcWork.left),
                    static_cast<float>(mi.rcWork.bottom - mi.rcWork.top)
                };
                info.dpi_scale = query_monitor_dpi_scale(hmon);
                info.is_primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
                c->list.push_back(std::move(info));
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    if (ctx.list.empty()) return PlatformWindow::monitors();
    return ctx.list;
}

WindowAppearance Win32Window::appearance() const {
    DWORD value = 0;
    DWORD size = sizeof(value);
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &key) == ERROR_SUCCESS) {
        RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, nullptr,
                         reinterpret_cast<LPBYTE>(&value), &size);
        RegCloseKey(key);
        return value == 1 ? WindowAppearance::Light : WindowAppearance::Dark;
    }
    return WindowAppearance::Dark;
}

std::string Win32Window::clipboard_text() const {
    if (!open_clipboard_with_retry(hwnd_)) return {};
    std::string result;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        const SIZE_T max_wchars = GlobalSize(h) / sizeof(wchar_t);
        if (const wchar_t* wstr = static_cast<const wchar_t*>(GlobalLock(h))) {
            const size_t wlen = wcsnlen(wstr, max_wchars);
            if (wlen > 0) {
                int len = WideCharToMultiByte(CP_UTF8, 0, wstr, static_cast<int>(wlen), nullptr, 0, nullptr, nullptr);
                if (len > 0) {
                    result.resize(static_cast<size_t>(len));
                    WideCharToMultiByte(CP_UTF8, 0, wstr, static_cast<int>(wlen), result.data(), len, nullptr, nullptr);
                }
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return result;
}

void Win32Window::set_clipboard_text(std::string_view text) const {
    if (!open_clipboard_with_retry(hwnd_)) return;
    EmptyClipboard();
    std::wstring w = utf8_to_wide(std::string(text));
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* dst = GlobalLock(h)) {
            std::memcpy(dst, w.c_str(), bytes);
            GlobalUnlock(h);
            if (!SetClipboardData(CF_UNICODETEXT, h)) {
                GlobalFree(h);
            }
        } else {
            GlobalFree(h);
        }
    }
    CloseClipboard();
}

std::optional<ClipboardImage> Win32Window::clipboard_image_rgba8() const {
    if (!open_clipboard_with_retry(hwnd_)) return std::nullopt;
    std::optional<ClipboardImage> result;

    const UINT fmt = IsClipboardFormatAvailable(CF_DIBV5) ? CF_DIBV5
                   : (IsClipboardFormatAvailable(CF_DIB) ? CF_DIB : 0u);
    if (fmt != 0) {
        if (HANDLE h = GetClipboardData(fmt)) {
            if (const auto* raw = static_cast<const uint8_t*>(GlobalLock(h))) {
                const SIZE_T total_size = GlobalSize(h);
                if (total_size >= sizeof(BITMAPINFOHEADER)) {
                    const auto* bih = reinterpret_cast<const BITMAPINFOHEADER*>(raw);
                    const bool header_ok = (bih->biSize >= sizeof(BITMAPINFOHEADER) && bih->biSize <= total_size);
                    const int64_t raw_h = static_cast<int64_t>(bih->biHeight);
                    const bool top_down = raw_h < 0;
                    const int64_t h_px64 = top_down ? -raw_h : raw_h;
                    const int w = bih->biWidth;
                    const int bpp = bih->biBitCount;
                    if (header_ok && w > 0 && h_px64 > 0 && w <= 16384 && h_px64 <= 16384 &&
                        (bpp == 32 || bpp == 24) &&
                        (bih->biCompression == BI_RGB || bih->biCompression == BI_BITFIELDS)) {
                        const int h_px = static_cast<int>(h_px64);
                        size_t pixel_offset = bih->biSize;
                        uint32_t r_mask = 0x00FF0000u;
                        uint32_t g_mask = 0x0000FF00u;
                        uint32_t b_mask = 0x000000FFu;
                        uint32_t a_mask = 0xFF000000u;
                        bool has_explicit_masks = false;
                        if (bih->biCompression == BI_BITFIELDS) {
                            if (bih->biSize >= sizeof(BITMAPV4HEADER)) {
                                const auto* v4 = reinterpret_cast<const BITMAPV4HEADER*>(raw);
                                r_mask = v4->bV4RedMask;
                                g_mask = v4->bV4GreenMask;
                                b_mask = v4->bV4BlueMask;
                                a_mask = v4->bV4AlphaMask;
                                has_explicit_masks = true;
                            } else if (bih->biSize == sizeof(BITMAPINFOHEADER) &&
                                       pixel_offset + 12u <= total_size) {
                                std::memcpy(&r_mask, raw + pixel_offset + 0u, 4u);
                                std::memcpy(&g_mask, raw + pixel_offset + 4u, 4u);
                                std::memcpy(&b_mask, raw + pixel_offset + 8u, 4u);
                                a_mask = 0u;
                                pixel_offset += 12u;
                                has_explicit_masks = true;
                            }
                        }
                        if (bih->biClrUsed > 0) {
                            pixel_offset += static_cast<size_t>(bih->biClrUsed) * 4u;
                        }
                        const size_t src_stride = (static_cast<size_t>(w) * static_cast<size_t>(bpp) + 31u) / 32u * 4u;
                        const size_t img_bytes = src_stride * static_cast<size_t>(h_px);
                        if (pixel_offset <= total_size && img_bytes <= total_size - pixel_offset) {
                            ClipboardImage img{};
                            img.width = w;
                            img.height = h_px;
                            img.rgba8.resize(static_cast<size_t>(w) * static_cast<size_t>(h_px) * 4u);
                            const uint8_t* src_base = raw + pixel_offset;

                            bool any_nonzero_alpha = false;
                            const bool standard_bgra = (!has_explicit_masks) ||
                                (r_mask == 0x00FF0000u && g_mask == 0x0000FF00u && b_mask == 0x000000FFu &&
                                 (a_mask == 0xFF000000u || a_mask == 0u));
                            if (bpp == 32 && (!has_explicit_masks || a_mask != 0u)) {
                                for (int y = 0; y < h_px && !any_nonzero_alpha; ++y) {
                                    const uint8_t* srow = src_base + static_cast<size_t>(y) * src_stride;
                                    for (int x = 0; x < w; ++x) {
                                        uint32_t px32 = 0;
                                        std::memcpy(&px32, srow + static_cast<size_t>(x) * 4u, 4u);
                                        const uint8_t a = has_explicit_masks
                                            ? extract_bitfield_channel(px32, a_mask)
                                            : srow[x * 4 + 3];
                                        if (a != 0u) { any_nonzero_alpha = true; break; }
                                    }
                                }
                            }

                            for (int y = 0; y < h_px; ++y) {
                                const int sy = top_down ? y : (h_px - 1 - y);
                                const uint8_t* srow = src_base + static_cast<size_t>(sy) * src_stride;
                                uint8_t* drow = img.rgba8.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;
                                if (bpp == 32) {
                                    if (standard_bgra) {
                                        const bool use_alpha = any_nonzero_alpha && (!has_explicit_masks || a_mask != 0u);
                                        for (int x = 0; x < w; ++x) {
                                            drow[x * 4 + 0] = srow[x * 4 + 2];
                                            drow[x * 4 + 1] = srow[x * 4 + 1];
                                            drow[x * 4 + 2] = srow[x * 4 + 0];
                                            drow[x * 4 + 3] = use_alpha ? srow[x * 4 + 3] : 255u;
                                        }
                                    } else {
                                        const bool use_alpha = any_nonzero_alpha && (a_mask != 0u);
                                        for (int x = 0; x < w; ++x) {
                                            uint32_t px32 = 0;
                                            std::memcpy(&px32, srow + static_cast<size_t>(x) * 4u, 4u);
                                            drow[x * 4 + 0] = extract_bitfield_channel(px32, r_mask);
                                            drow[x * 4 + 1] = extract_bitfield_channel(px32, g_mask);
                                            drow[x * 4 + 2] = extract_bitfield_channel(px32, b_mask);
                                            drow[x * 4 + 3] = use_alpha ? extract_bitfield_channel(px32, a_mask) : 255u;
                                        }
                                    }
                                } else {
                                    for (int x = 0; x < w; ++x) {
                                        drow[x * 4 + 0] = srow[x * 3 + 2];
                                        drow[x * 4 + 1] = srow[x * 3 + 1];
                                        drow[x * 4 + 2] = srow[x * 3 + 0];
                                        drow[x * 4 + 3] = 255u;
                                    }
                                }
                            }
                            result = std::move(img);
                        }
                    }
                }
                GlobalUnlock(h);
            }
        }
    }
    CloseClipboard();
    return result;
}

bool Win32Window::set_clipboard_image_rgba8(int width, int height, const uint8_t* rgba8) const {
    if (!rgba8 || width <= 0 || height <= 0 || width > 16384 || height > 16384) return false;
    if (!open_clipboard_with_retry(hwnd_)) return false;
    EmptyClipboard();

    const size_t pixel_bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    const size_t total_bytes = sizeof(BITMAPV5HEADER) + pixel_bytes;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, total_bytes);
    if (!h) {
        CloseClipboard();
        return false;
    }

    bool ok = false;
    if (auto* dst = static_cast<uint8_t*>(GlobalLock(h))) {
        auto* hdr = reinterpret_cast<BITMAPV5HEADER*>(dst);
        std::memset(hdr, 0, sizeof(BITMAPV5HEADER));
        hdr->bV5Size = sizeof(BITMAPV5HEADER);
        hdr->bV5Width = width;
        hdr->bV5Height = height; // bottom-up BGRA8 for maximum Win32 app compatibility
        hdr->bV5Planes = 1;
        hdr->bV5BitCount = 32;
        hdr->bV5Compression = BI_BITFIELDS;
        hdr->bV5SizeImage = static_cast<DWORD>(pixel_bytes);
        hdr->bV5RedMask   = 0x00FF0000u;
        hdr->bV5GreenMask = 0x0000FF00u;
        hdr->bV5BlueMask  = 0x000000FFu;
        hdr->bV5AlphaMask = 0xFF000000u;
        hdr->bV5CSType    = 0x73524742u; // LCS_sRGB without MinGW multi-char literal warning
        hdr->bV5Intent    = LCS_GM_IMAGES;

        uint8_t* px = dst + sizeof(BITMAPV5HEADER);
        const size_t row_px = static_cast<size_t>(width);
        for (int y = 0; y < height; ++y) {
            const uint8_t* srow = rgba8 + static_cast<size_t>(height - 1 - y) * row_px * 4u;
            uint8_t* drow = px + static_cast<size_t>(y) * row_px * 4u;
            for (int x = 0; x < width; ++x) {
                drow[x * 4 + 0] = srow[x * 4 + 2]; // B
                drow[x * 4 + 1] = srow[x * 4 + 1]; // G
                drow[x * 4 + 2] = srow[x * 4 + 0]; // R
                drow[x * 4 + 3] = srow[x * 4 + 3]; // A
            }
        }
        GlobalUnlock(h);
        if (SetClipboardData(CF_DIBV5, h) != nullptr) {
            ok = true;
        } else {
            GlobalFree(h);
        }
    } else {
        GlobalFree(h);
    }

    CloseClipboard();
    return ok;
}

void Win32Window::set_cursor(CursorKind kind) {
    if (cursor_ == kind) return;
    cursor_ = kind;
    if (!hwnd_) return;
    if (GetCapture() == hwnd_) {
        apply_cursor();
        return;
    }
    POINT pt{};
    if (GetCursorPos(&pt)) {
        const LRESULT ht = SendMessageW(hwnd_, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y));
        if (ht == HTCLIENT) {
            apply_cursor();
        }
    }
}

namespace {

HCURSOR create_zoom_cursor(bool zoom_in) {
    const int kSize = std::clamp(GetSystemMetrics(SM_CXCURSOR), 24, 64);
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = kSize;
    bi.bV5Height = -kSize; // top-down BGRA
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask  = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;

    HDC hdc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP color_bmp = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi),
                                         DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if (!color_bmp || !bits) {
        if (color_bmp) DeleteObject(color_bmp);
        return nullptr;
    }

    auto* px = static_cast<uint8_t*>(bits);
    std::memset(px, 0, static_cast<size_t>(kSize) * static_cast<size_t>(kSize) * 4u);

    // Normalize geometry to a 32x32 design grid so the lens is perfectly round at any DPI cursor size.
    const float scale = static_cast<float>(kSize) / 32.0f;
    const float cx = 11.5f * scale;
    const float cy = 11.5f * scale;
    const float r_inner = 6.2f * scale;
    const float r_ring_outer = 8.0f * scale;
    const float r_halo_outer = 9.0f * scale;

    // Handle segment from ring edge at 45 deg out toward bottom-right
    const float h_x0 = cx + 5.7f * scale;
    const float h_y0 = cy + 5.7f * scale;
    const float h_x1 = cx + 12.2f * scale;
    const float h_y1 = cy + 12.2f * scale;
    const float h_rad = 1.55f * scale;
    const float h_halo = 2.45f * scale;

    // Plus/minus bar dimensions
    const float sym_half_len = 3.6f * scale;
    const float sym_half_w   = 0.85f * scale;

    auto sd_segment = [](float px_, float py_, float ax, float ay, float bx, float by) -> float {
        const float pax = px_ - ax, pay = py_ - ay;
        const float bax = bx - ax,  bay = by - ay;
        const float h = std::clamp((pax * bax + pay * bay) / std::max(1e-6f, bax * bax + bay * bay), 0.0f, 1.0f);
        return std::hypot(pax - bax * h, pay - bay * h);
    };

    auto over = [](float& dr, float& dg, float& db, float& da, float sr, float sg, float sb, float sa) {
        const float inv = 1.0f - sa;
        dr = sr * sa + dr * inv;
        dg = sg * sa + dg * inv;
        db = sb * sa + db * inv;
        da = sa + da * inv;
    };

    // 4x4 supersampled analytical SDF rasterization for smooth circular edges & crisp +/- sign.
    constexpr int kSub = 4;
    constexpr float kInvSub = 1.0f / static_cast<float>(kSub);
    constexpr float kInvSamples = 1.0f / static_cast<float>(kSub * kSub);

    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            float acc_r = 0.0f, acc_g = 0.0f, acc_b = 0.0f, acc_a = 0.0f;
            for (int sy = 0; sy < kSub; ++sy) {
                const float py_s = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * kInvSub;
                for (int sx = 0; sx < kSub; ++sx) {
                    const float px_s = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * kInvSub;
                    const float d_center = std::hypot(px_s - cx, py_s - cy);
                    const float d_handle = sd_segment(px_s, py_s, h_x0, h_y0, h_x1, h_y1);

                    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;

                    // 1. Subtle pure-white outer halo (keeps dark rim readable on dark canvases)
                    if (d_center <= r_halo_outer || d_handle <= h_halo) {
                        over(r, g, b, a, 1.0f, 1.0f, 1.0f, 0.90f);
                    }
                    // 2. Clean white glass fill inside the lens
                    if (d_center <= r_inner) {
                        over(r, g, b, a, 1.0f, 1.0f, 1.0f, 0.85f);
                    }
                    // 3. Smooth circular rim + rounded handle in deep charcoal
                    const bool in_ring = (d_center >= r_inner && d_center <= r_ring_outer);
                    const bool in_handle = (d_handle <= h_rad && d_center >= r_inner);
                    if (in_ring || in_handle) {
                        over(r, g, b, a, 0.12f, 0.12f, 0.13f, 1.0f);
                    }
                    // 4. Crisp '-' (and vertical bar for '+') centered inside lens
                    const float adx = std::fabs(px_s - cx);
                    const float ady = std::fabs(py_s - cy);
                    const bool in_minus = (adx <= sym_half_len && ady <= sym_half_w);
                    const bool in_plus  = zoom_in && (ady <= sym_half_len && adx <= sym_half_w);
                    if (in_minus || in_plus) {
                        over(r, g, b, a, 0.10f, 0.10f, 0.11f, 1.0f);
                    }

                    acc_r += r;
                    acc_g += g;
                    acc_b += b;
                    acc_a += a;
                }
            }

            // Win32 CreateIconIndirect expects STRAIGHT (unpremultiplied) BGRA8 in the color DIB;
            // writing premultiplied RGB causes Windows to premultiply a second time (dark halos).
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(kSize) + static_cast<size_t>(x)) * 4u;
            const float out_a = acc_a * kInvSamples;
            if (out_a > 1e-4f) {
                const float inv_a = 1.0f / acc_a;
                px[idx + 0] = static_cast<uint8_t>(std::clamp(std::lround(acc_b * inv_a * 255.0f), 0l, 255l));
                px[idx + 1] = static_cast<uint8_t>(std::clamp(std::lround(acc_g * inv_a * 255.0f), 0l, 255l));
                px[idx + 2] = static_cast<uint8_t>(std::clamp(std::lround(acc_r * inv_a * 255.0f), 0l, 255l));
                px[idx + 3] = static_cast<uint8_t>(std::clamp(std::lround(out_a * 255.0f), 0l, 255l));
            }
        }
    }

    // Zero-initialized 1-bit AND mask (passing nullptr to CreateBitmap leaves uninitialized garbage bits!).
    const size_t mask_row_bytes = (static_cast<size_t>(kSize) + 15u) / 16u * 2u; // WORD-aligned per GDI spec
    std::vector<uint8_t> mask_bits(mask_row_bytes * static_cast<size_t>(kSize), 0u);
    HBITMAP mask_bmp = CreateBitmap(kSize, kSize, 1, 1, mask_bits.data());
    ICONINFO ii{};
    ii.fIcon = FALSE; // Cursor
    ii.xHotspot = static_cast<DWORD>(std::lround(cx));
    ii.yHotspot = static_cast<DWORD>(std::lround(cy));
    ii.hbmMask = mask_bmp;
    ii.hbmColor = color_bmp;
    HCURSOR cur = reinterpret_cast<HCURSOR>(CreateIconIndirect(&ii));
    DeleteObject(color_bmp);
    if (mask_bmp) DeleteObject(mask_bmp);
    return cur;
}

} // namespace

void Win32Window::apply_cursor() {
    if (cursor_ == CursorKind::Hidden) {
        SetCursor(nullptr);
        return;
    }
    if (cursor_ == CursorKind::ZoomIn) {
        if (!zoom_in_cursor_) zoom_in_cursor_ = create_zoom_cursor(true);
        if (zoom_in_cursor_) {
            SetCursor(zoom_in_cursor_);
            return;
        }
    } else if (cursor_ == CursorKind::ZoomOut) {
        if (!zoom_out_cursor_) zoom_out_cursor_ = create_zoom_cursor(false);
        if (zoom_out_cursor_) {
            SetCursor(zoom_out_cursor_);
            return;
        }
    }
    LPCWSTR idc = IDC_ARROW;
    switch (cursor_) {
        case CursorKind::Hand:      idc = IDC_HAND; break;
        case CursorKind::IBeam:     idc = IDC_IBEAM; break;
        case CursorKind::ResizeEW:  idc = IDC_SIZEWE; break;
        case CursorKind::ResizeNS:  idc = IDC_SIZENS; break;
        case CursorKind::Crosshair: idc = IDC_CROSS; break;
        default:                    idc = IDC_ARROW; break;
    }
    SetCursor(LoadCursorW(nullptr, idc));
}

void Win32Window::set_capture(bool capture) {
    if (!hwnd_) return;
    if (capture) {
        SetCapture(hwnd_);
    } else if (GetCapture() == hwnd_) {
        releasing_capture_ = true;
        ReleaseCapture();
        releasing_capture_ = false;
    }
}

void Win32Window::invalidate() {
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Win32Window::pump_events() {
    if (hwnd_ && is_wintab_context_active()) {
        drain_wintab_packets(hwnd_);
    }
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            open_ = false;
            PostQuitMessage(static_cast<int>(msg.wParam));
            return;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void Win32Window::wait_events() {
    WaitMessage();
}

void Win32Window::wait_events_timeout(int timeout_ms) {
    if (timeout_ms < 0) {
        WaitMessage();
        return;
    }
    MsgWaitForMultipleObjectsEx(0, nullptr, static_cast<DWORD>(timeout_ms),
                                QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

ExternalDragResult Win32Window::start_external_file_drag(const FileDragOptions& drag) {
    if (!drag.valid()) return ExternalDragResult::Cancelled;
    HGLOBAL hdrop = build_cf_hdrop_global(drag.paths);
    if (!hdrop) return ExternalDragResult::Cancelled;

    // DoDragDrop enters a modal OLE loop that blocks until pointer release; avoid hanging if no button is held.
    if ((GetKeyState(VK_LBUTTON) & 0x8000) == 0 && (GetKeyState(VK_RBUTTON) & 0x8000) == 0) {
        GlobalFree(hdrop);
        return ExternalDragResult::Cancelled;
    }

    const HRESULT ole_hr = OleInitialize(nullptr);
    if (FAILED(ole_hr)) {
        GlobalFree(hdrop);
        return ExternalDragResult::Unsupported;
    }

    ReleaseCapture();
    auto* data_obj = new PrismaFileDataObject(hdrop); // Takes ownership of `hdrop`
    auto* drop_src = new PrismaFileDropSource();

    const DWORD allowed = DROPEFFECT_COPY | (drag.allow_move ? DROPEFFECT_MOVE : 0);
    DWORD effect = DROPEFFECT_NONE;
    const HRESULT hr = DoDragDrop(data_obj, drop_src, allowed, &effect);

    drop_src->Release();
    data_obj->Release();
    OleUninitialize();

    if (hr == DRAGDROP_S_DROP && effect != DROPEFFECT_NONE) {
        return ((effect & DROPEFFECT_MOVE) != 0) ? ExternalDragResult::Moved : ExternalDragResult::Copied;
    }
    return ExternalDragResult::Cancelled;
}

void Win32Window::wake_event_loop() const {
    if (hwnd_) {
        PostMessageW(hwnd_, kMsgWakeLoop, 0, 0);
    }
}

std::optional<std::string> Win32Window::open_file_dialog(const FileDialogOptions& opts) const {
    wchar_t file_buf[4096] = {};
    if (!opts.default_name.empty()) {
        std::wstring def = utf8_to_wide(opts.default_name);
        wcsncpy_s(file_buf, def.c_str(), _TRUNCATE);
    }
    std::wstring filter = build_win32_filter(opts.filters);
    std::wstring title = utf8_to_wide(opts.title);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(file_buf));
    ofn.lpstrTitle = title.empty() ? nullptr : title.c_str();
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        return wide_to_utf8(file_buf);
    }
    return std::nullopt;
}

std::vector<std::string> Win32Window::open_files_dialog(const FileDialogOptions& opts) const {
    std::vector<wchar_t> file_buf(65536, L'\0');
    std::wstring filter = build_win32_filter(opts.filters);
    std::wstring title = utf8_to_wide(opts.title);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = file_buf.data();
    ofn.nMaxFile = static_cast<DWORD>(file_buf.size());
    ofn.lpstrTitle = title.empty() ? nullptr : title.c_str();
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_NOCHANGEDIR;

    std::vector<std::string> results;
    if (!GetOpenFileNameW(&ofn)) return results;

    const wchar_t* p = file_buf.data();
    std::wstring first(p);
    p += first.size() + 1;
    if (*p == L'\0') {
        // Single file selected
        results.push_back(wide_to_utf8(first.c_str()));
        return results;
    }
    // Multiple files selected: first string is directory, followed by NUL-separated filenames
    while (*p != L'\0') {
        std::wstring name(p);
        p += name.size() + 1;
        std::wstring full = first;
        if (!full.empty() && full.back() != L'\\' && full.back() != L'/') full.push_back(L'\\');
        full += name;
        results.push_back(wide_to_utf8(full.c_str()));
    }
    return results;
}

std::optional<std::string> Win32Window::open_folder_dialog(const FileDialogOptions& opts) const {
    auto run_dialog = [](HWND owner, const std::string& title) -> std::optional<std::string> {
        std::optional<std::string> result;
        IFileOpenDialog* dlg = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL,
                                       IID_IFileOpenDialog, reinterpret_cast<void**>(&dlg))) && dlg) {
            DWORD flags = 0;
            if (SUCCEEDED(dlg->GetOptions(&flags))) {
                dlg->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
            }
            if (!title.empty()) {
                std::wstring wtitle = utf8_to_wide(title);
                dlg->SetTitle(wtitle.c_str());
            }
            if (SUCCEEDED(dlg->Show(owner))) {
                IShellItem* item = nullptr;
                if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                    PWSTR path = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                        result = wide_to_utf8(path);
                        CoTaskMemFree(path);
                    }
                    item->Release();
                }
            }
            dlg->Release();
        }
        return result;
    };

    const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (co_hr == RPC_E_CHANGED_MODE) {
        // Host thread is initialized as MTA; run the STA-only Shell dialog on a dedicated STA thread.
        std::optional<std::string> result;
        std::thread sta_thread([&, owner = hwnd_]() {
            const HRESULT thr_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            if (SUCCEEDED(thr_hr)) {
                result = run_dialog(owner, opts.title);
                CoUninitialize();
            }
        });
        sta_thread.join();
        return result;
    }

    const bool need_uninit = SUCCEEDED(co_hr);
    std::optional<std::string> result = SUCCEEDED(co_hr) ? run_dialog(hwnd_, opts.title) : std::nullopt;
    if (need_uninit) CoUninitialize();
    return result;
}

std::optional<std::string> Win32Window::save_file_dialog(const FileDialogOptions& opts) const {
    wchar_t file_buf[4096] = {};
    if (!opts.default_name.empty()) {
        std::wstring def = utf8_to_wide(opts.default_name);
        wcsncpy_s(file_buf, def.c_str(), _TRUNCATE);
    }
    std::wstring filter = build_win32_filter(opts.filters);
    std::wstring title = utf8_to_wide(opts.title);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(file_buf));
    ofn.lpstrTitle = title.empty() ? nullptr : title.c_str();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn)) {
        return wide_to_utf8(file_buf);
    }
    return std::nullopt;
}

LRESULT CALLBACK Win32Window::static_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    Win32Window* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<Win32Window*>(cs->lpCreateParams);
        if (self) self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handle_msg(hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void Win32Window::release_held_inputs_on_focus_loss(HWND hwnd) {
    set_pointer_lock(false);
    pending_high_surrogate_ = 0;

    if (is_wintab_context_active()) {
        wintab_in_proximity_ = false;
        std::vector<PointerEvent> cancel_events;
        wintab_coalescer_.set_proximity(false, read_modifiers(), cancel_events);
        if (cbs_.on_pointer) {
            for (auto& ev : cancel_events) cbs_.on_pointer(ev);
        }
    }

    if (held_mouse_buttons_ != 0 && cbs_.on_mouse_up) {
        const uint32_t mask = held_mouse_buttons_;
        held_mouse_buttons_ = 0;
        const Modifiers mods = read_modifiers();
        auto emit_up = [&](MouseButton btn) {
            MouseUpEvent ev{};
            ev.position = last_mouse_;
            ev.button = btn;
            ev.mods = mods;
            cbs_.on_mouse_up(ev);
        };
        if (mask & pointer_buttons::Left)   emit_up(MouseButton::Left);
        if (mask & pointer_buttons::Right)  emit_up(MouseButton::Right);
        if (mask & pointer_buttons::Middle) emit_up(MouseButton::Middle);
    } else {
        held_mouse_buttons_ = 0;
    }

    if (!held_keys_.empty() && cbs_.on_key) {
        std::vector<uint32_t> keys;
        keys.swap(held_keys_);
        for (uint32_t vk : keys) {
            KeyEvent ev{};
            ev.key_code = vk;
            ev.pressed = false;
            ev.mods = {};
            cbs_.on_key(ev);
        }
    } else {
        held_keys_.clear();
    }
    (void)hwnd;
}

bool Win32Window::handle_wm_pointer(HWND hwnd, UINT msg, WPARAM wParam) {
    if (!cbs_.on_pointer) return false;

    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) return false;
    auto pGetPointerType = reinterpret_cast<PFN_GetPointerType>(reinterpret_cast<void*>(GetProcAddress(user32, "GetPointerType")));
    auto pGetPointerPenInfo = reinterpret_cast<PFN_GetPointerPenInfo>(reinterpret_cast<void*>(GetProcAddress(user32, "GetPointerPenInfo")));
    auto pGetPointerPenInfoHistory = reinterpret_cast<PFN_GetPointerPenInfoHistory>(reinterpret_cast<void*>(GetProcAddress(user32, "GetPointerPenInfoHistory")));
    auto pGetPointerTouchInfo = reinterpret_cast<PFN_GetPointerTouchInfo>(reinterpret_cast<void*>(GetProcAddress(user32, "GetPointerTouchInfo")));
    if (!pGetPointerType) return false;

    const UINT32 pid = GET_POINTERID_WPARAM(wParam);
    POINTER_INPUT_TYPE ptype = PT_POINTER;
    if (!pGetPointerType(pid, &ptype)) return false;
    if (ptype != PT_PEN && ptype != PT_TOUCH) return false;

    // Active Context Isolation: when an explicit WinTab context is open, suppress WM_POINTER pen
    // events (returning true so DefWindowProcW does not synthesize duplicate WM_LBUTTONDOWN blobs)
    // while keeping multi-touch PT_TOUCH gestures active.
    if (ptype == PT_PEN && is_wintab_context_active()) {
        drain_wintab_packets(hwnd);
        return true;
    }

    if (msg == WM_POINTERLEAVE) {
        if (GetCapture() != hwnd) {
            PointerEvent leave_ev{};
            leave_ev.pointer_id = pid;
            leave_ev.pointer_type = (ptype == PT_TOUCH) ? PointerType::Touch : PointerType::Pen;
            leave_ev.action = PointerAction::Move;
            leave_ev.is_primary = IS_POINTER_PRIMARY_WPARAM(wParam);
            leave_ev.sample.position = {-10000.0f, -10000.0f};
            leave_ev.sample.pressure = 0.0f;
            leave_ev.sample.timestamp_us = monotonic_now_us();
            leave_ev.coalesced.push_back(leave_ev.sample);
            leave_ev.mods = read_modifiers();
            cbs_.on_pointer(leave_ev);
        }
        return true;
    }

    if (msg == WM_POINTERDOWN && GetFocus() != hwnd) {
        SetFocus(hwnd);
    }
    PointerEvent ev{};
    ev.pointer_id = pid;
    ev.mods = read_modifiers();
    ev.action = (msg == WM_POINTERDOWN) ? PointerAction::Down
              : (msg == WM_POINTERUP) ? PointerAction::Up
              : (msg == WM_POINTERCAPTURECHANGED) ? PointerAction::Cancel
              : PointerAction::Move;

    auto fill_from_pen = [&](const POINTER_PEN_INFO& pen, bool force_zero_pressure) -> PointerSample {
        POINT pt = pen.pointerInfo.ptPixelLocation;
        ScreenToClient(hwnd, &pt);
        const bool in_contact = !force_zero_pressure &&
                                ((pen.pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT) != 0);
        PointerSample s{};
        s.position = {pt.x / dpi_scale_, pt.y / dpi_scale_};
        if (!in_contact) {
            s.pressure = 0.0f;
        } else if (pen.penMask & PEN_MASK_PRESSURE) {
            s.pressure = std::clamp(static_cast<float>(pen.pressure) / 1024.0f, 0.0f, 1.0f);
        } else {
            s.pressure = 1.0f;
        }
        s.tilt_x = (pen.penMask & PEN_MASK_TILT_X) ? std::clamp(static_cast<float>(pen.tiltX), -90.0f, 90.0f) : 0.0f;
        s.tilt_y = (pen.penMask & PEN_MASK_TILT_Y) ? std::clamp(static_cast<float>(pen.tiltY), -90.0f, 90.0f) : 0.0f;
        s.twist  = (pen.penMask & PEN_MASK_ROTATION) ? std::clamp(static_cast<float>(pen.rotation), 0.0f, 360.0f) : 0.0f;
        s.timestamp_us = qpc_to_microseconds(pen.pointerInfo.PerformanceCount);
        return s;
    };

    if (ptype == PT_PEN && pGetPointerPenInfo) {
        POINTER_PEN_INFO pen{};
        if (!pGetPointerPenInfo(pid, &pen)) return false;

        const bool is_eraser = (pen.penFlags & (PEN_FLAG_ERASER | PEN_FLAG_INVERTED)) != 0;
        const bool is_up_or_cancel = (ev.action == PointerAction::Up || ev.action == PointerAction::Cancel);
        ev.pointer_type = is_eraser ? PointerType::Eraser : PointerType::Pen;
        ev.is_primary = (pen.pointerInfo.pointerFlags & POINTER_FLAG_PRIMARY) != 0;
        if (!is_up_or_cancel && (pen.pointerInfo.pointerFlags & POINTER_FLAG_FIRSTBUTTON)) {
            ev.buttons_mask |= pointer_buttons::Left;
        }
        if (pen.pointerInfo.pointerFlags & POINTER_FLAG_SECONDBUTTON) ev.buttons_mask |= pointer_buttons::Right;
        if (pen.penFlags & PEN_FLAG_BARREL) ev.buttons_mask |= pointer_buttons::Barrel;
        if (is_eraser) ev.buttons_mask |= pointer_buttons::Eraser;
        const bool is_secondary_btn =
            (pen.pointerInfo.ButtonChangeType == POINTER_CHANGE_SECONDBUTTON_DOWN) ||
            (pen.pointerInfo.ButtonChangeType == POINTER_CHANGE_SECONDBUTTON_UP) ||
            ((pen.pointerInfo.pointerFlags & POINTER_FLAG_SECONDBUTTON) != 0);
        ev.button = is_secondary_btn ? MouseButton::Right : MouseButton::Left;

        ev.sample = fill_from_pen(pen, is_up_or_cancel);

        // Win32 GetPointerPenInfoHistory returns entries in reverse chronological order
        // (index 0 = most recent, index count-1 = oldest); iterate backwards for chronological strokes.
        if (ev.action == PointerAction::Move && pGetPointerPenInfoHistory && pen.pointerInfo.historyCount > 1) {
            UINT32 count = std::min<UINT32>(pen.pointerInfo.historyCount, 128u);
            std::vector<POINTER_PEN_INFO> hist(count);
            if (pGetPointerPenInfoHistory(pid, &count, hist.data()) && count > 0) {
                ev.coalesced.reserve(count);
                for (UINT32 i = count; i > 0; --i) {
                    ev.coalesced.push_back(fill_from_pen(hist[i - 1], false));
                }
            }
        }
        if (ev.coalesced.empty()) ev.coalesced.push_back(ev.sample);
    } else if (ptype == PT_TOUCH && pGetPointerTouchInfo) {
        POINTER_TOUCH_INFO touch{};
        if (!pGetPointerTouchInfo(pid, &touch)) return false;
        POINT pt = touch.pointerInfo.ptPixelLocation;
        ScreenToClient(hwnd, &pt);
        const bool is_up_or_cancel = (ev.action == PointerAction::Up || ev.action == PointerAction::Cancel);
        const bool in_contact = !is_up_or_cancel && ((touch.pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT) != 0);
        ev.pointer_type = PointerType::Touch;
        ev.is_primary = (touch.pointerInfo.pointerFlags & POINTER_FLAG_PRIMARY) != 0;
        if (in_contact) ev.buttons_mask |= pointer_buttons::Left;
        ev.sample.position = {pt.x / dpi_scale_, pt.y / dpi_scale_};
        ev.sample.pressure = !in_contact
                                 ? 0.0f
                                 : ((touch.touchMask & TOUCH_MASK_PRESSURE)
                                        ? std::clamp(static_cast<float>(touch.pressure) / 1024.0f, 0.0f, 1.0f)
                                        : 1.0f);
        ev.sample.timestamp_us = qpc_to_microseconds(touch.pointerInfo.PerformanceCount);
        ev.coalesced.push_back(ev.sample);
    } else {
        return false;
    }

    last_mouse_ = ev.sample.position;
    has_last_mouse_ = true;
    cbs_.on_pointer(ev);
    return true;
}

bool Win32Window::should_suppress_win32_mouse(HWND hwnd) {
    const bool synthetic = cbs_.on_pointer && is_synthetic_pen_or_touch_mouse();
    const bool wt_active = is_wintab_context_active();
    if (wt_active && !synthetic) {
        drain_wintab_packets(hwnd);
    }
    const MouseSuppressionDecision decision = evaluate_win32_mouse_suppression(
        synthetic,
        wt_active,
        wintab_in_proximity_,
        wintab_coalescer_.is_tip_down(),
        monotonic_now_us(),
        last_wintab_packet_us_);

    if (decision == MouseSuppressionDecision::SuppressSyntheticPenOrTouch ||
        decision == MouseSuppressionDecision::SuppressActiveWinTab) {
        return true;
    }
    if (decision == MouseSuppressionDecision::RecoverStaleWinTabAndAllowMouse) {
        wintab_in_proximity_ = false;
        std::vector<PointerEvent> cancel_events;
        wintab_coalescer_.set_proximity(false, read_modifiers(), cancel_events);
        if (cbs_.on_pointer) {
            for (auto& ev : cancel_events) cbs_.on_pointer(ev);
        }
    }
    return false;
}

bool Win32Window::drain_wintab_packets(HWND hwnd) {
    if (!wintab_ || !wintab_->ctx || !wintab_->WTPacketsGet || !cbs_.on_pointer || wintab_->packet_stride_bytes == 0) {
        return false;
    }

    std::vector<RawTabletPacket> raw_batch;
    std::vector<uint8_t> raw_bytes(64u * wintab_->packet_stride_bytes, 0);
    POINT client_origin{0, 0};
    ClientToScreen(hwnd, &client_origin);
    const WTPKT mask = wintab_->active_pkt_data;

    for (int iter = 0; iter < 16; ++iter) {
        const int count = wintab_->WTPacketsGet(wintab_->ctx, 64, raw_bytes.data());
        if (count <= 0) break;
        raw_batch.reserve(raw_batch.size() + static_cast<size_t>(count));

        for (int i = 0; i < count; ++i) {
            const uint8_t* ptr = raw_bytes.data() + static_cast<size_t>(i) * wintab_->packet_stride_bytes;
            ParsedWinTabPacket pkt{};
            if (!parse_wintab_packet_bytes(
                    std::span<const uint8_t>(ptr, wintab_->packet_stride_bytes),
                    static_cast<uint32_t>(mask),
                    pkt)) {
                continue;
            }

            RawTabletPacket rp{};
            rp.pointer_id = 1;
            rp.position_dip = map_tablet_axis_to_client_dip(
                pkt.x, pkt.y,
                wintab_->in_org_x, wintab_->in_org_y,
                wintab_->in_ext_x, wintab_->in_ext_y,
                static_cast<double>(wintab_->sys_org_x),
                static_cast<double>(wintab_->sys_org_y),
                static_cast<double>(wintab_->sys_ext_x),
                static_cast<double>(wintab_->sys_ext_y),
                static_cast<double>(client_origin.x),
                static_cast<double>(client_origin.y),
                dpi_scale_,
                true);

            if (wintab_->has_pressure_axis && (mask & kPK_NORMAL_PRESSURE)) {
                rp.pressure = normalize_tablet_pressure(static_cast<int64_t>(pkt.normal_pressure),
                                                        wintab_->min_pressure,
                                                        wintab_->max_pressure);
                rp.tip_down = (static_cast<LONG>(pkt.normal_pressure) > wintab_->min_pressure) && (rp.pressure > 0.0f);
            } else {
                rp.tip_down = (pkt.buttons & 1u) != 0;
                rp.pressure = rp.tip_down ? 1.0f : 0.0f;
            }

            if (wintab_->has_tangent_pressure && (mask & kPK_TANGENT_PRESSURE)) {
                rp.tangential_pressure = normalize_tablet_pressure(static_cast<int64_t>(pkt.tangent_pressure),
                                                                   wintab_->min_tangent_pressure,
                                                                   wintab_->max_tangent_pressure);
            }

            const PlanarTilt tilt = spherical_orientation_to_tilt_deg(
                static_cast<float>(pkt.orient_azimuth) * wintab_->azimuth_scale_deg,
                static_cast<float>(pkt.orient_altitude) * wintab_->altitude_scale_deg,
                wintab_->has_orientation && ((mask & kPK_ORIENTATION) != 0));
            rp.tilt_x = tilt.tilt_x;
            rp.tilt_y = tilt.tilt_y;
            rp.twist = (wintab_->has_orientation && ((mask & kPK_ORIENTATION) != 0))
                           ? std::clamp(static_cast<float>(pkt.orient_twist) * wintab_->twist_scale_deg, 0.0f, 360.0f)
                           : 0.0f;
            rp.timestamp_us = static_cast<uint64_t>(pkt.time_ms) * 1000ull;
            rp.barrel_down = (pkt.buttons & 2u) != 0;
            rp.secondary_barrel_down = (pkt.buttons & 4u) != 0;
            rp.is_eraser = (pkt.status & kTPS_INVERT) != 0;

            raw_batch.push_back(rp);
        }
        if (count < 64) break;
    }

    if (raw_batch.empty()) return false;

    wintab_in_proximity_ = true;
    last_wintab_packet_us_ = monotonic_now_us();
    std::vector<PointerEvent> events;
    wintab_coalescer_.process_packets(raw_batch, read_modifiers(), events);
    for (auto& ev : events) {
        last_mouse_ = ev.sample.position;
        has_last_mouse_ = true;
        cbs_.on_pointer(ev);
    }
    return true;
}

LRESULT Win32Window::handle_msg(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (is_wintab_context_active()) {
        if (msg == wintab_->msg_base + kWT_PROXIMITY_OFFSET) {
            const bool entering = (LOWORD(lParam) != 0);
            if (!entering) {
                drain_wintab_packets(hwnd);
            }
            wintab_in_proximity_ = entering;
            std::vector<PointerEvent> prox_events;
            wintab_coalescer_.set_proximity(entering, read_modifiers(), prox_events);
            if (cbs_.on_pointer) {
                for (auto& ev : prox_events) cbs_.on_pointer(ev);
            }
            return 0;
        }
        if (msg == wintab_->msg_base + kWT_CTXUPDATE_OFFSET) {
            wintab_->refresh_extents();
            return 0;
        }
        if (msg == wintab_->msg_base + kWT_PACKET_OFFSET) {
            drain_wintab_packets(hwnd);
            return 0;
        }
    }

    if (msg == WM_DISPLAYCHANGE && is_wintab_context_active()) {
        wintab_->refresh_extents();
    }

    if (msg == kMsgDpiChangedAfterParent) {
        const UINT new_dpi = GetDpiForWindow(hwnd);
        if (new_dpi > 0) {
            dpi_scale_ = std::max(1.0f, static_cast<float>(new_dpi) / 96.0f);
            if (cbs_.on_resize) cbs_.on_resize(phys_w_, phys_h_, dpi_scale_);
            if (cbs_.on_paint) cbs_.on_paint();
        }
        return 0;
    }

    switch (msg) {
        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
        case WM_POINTERCAPTURECHANGED:
        case WM_POINTERLEAVE:
            if (handle_wm_pointer(hwnd, msg, wParam)) return 0;
            break;

        case WM_NCCALCSIZE:
            if (!is_child_ && kind_ != WindowKind::PopUp &&
                decorations_ == WindowDecorations::ClientSide && wParam == TRUE) {
                if (IsZoomed(hwnd)) {
                    // When maximized, Win32 extends the frame off-screen by the sizing border;
                    // inset rgrc[0] so custom titlebar buttons never clip off the monitor edges.
                    auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                    const UINT dpi = GetDpiForWindow(hwnd);
                    const int frame_x = GetSystemMetricsForDpi(SM_CXFRAME, dpi) +
                                        GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                    const int frame_y = GetSystemMetricsForDpi(SM_CYFRAME, dpi) +
                                        GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                    params->rgrc[0].left   += frame_x;
                    params->rgrc[0].right  -= frame_x;
                    params->rgrc[0].top    += frame_y;
                    params->rgrc[0].bottom -= frame_y;
                }
                return 0; // Remove standard non-client frame while preserving native resize & Aero Snap
            }
            break;

        case WM_NCLBUTTONDOWN:
            if (!is_child_ && decorations_ == WindowDecorations::ClientSide && wParam == HTMAXBUTTON) {
                return 0; // Prevent Win32 from painting a legacy caption button over custom UI
            }
            break;

        case WM_NCLBUTTONUP:
            if (!is_child_ && decorations_ == WindowDecorations::ClientSide && wParam == HTMAXBUTTON) {
                toggle_maximize();
                return 0;
            }
            break;

        case WM_NCMOUSEMOVE:
            if (!is_child_ && decorations_ == WindowDecorations::ClientSide &&
                wParam == HTMAXBUTTON && cbs_.on_mouse_move) {
                if (!tracking_nc_mouse_leave_) {
                    TRACKMOUSEEVENT tme{};
                    tme.cbSize = sizeof(tme);
                    tme.dwFlags = TME_LEAVE | TME_NONCLIENT;
                    tme.hwndTrack = hwnd;
                    if (TrackMouseEvent(&tme)) {
                        tracking_nc_mouse_leave_ = true;
                    }
                }
                POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ScreenToClient(hwnd, &pt);
                MouseMoveEvent ev{};
                ev.position = {pt.x / dpi_scale_, pt.y / dpi_scale_};
                ev.delta = {};
                ev.mods = read_modifiers();
                cbs_.on_mouse_move(ev);
            }
            break;

        case WM_NCMOUSELEAVE: {
            tracking_nc_mouse_leave_ = false;
            if (!is_child_ && decorations_ == WindowDecorations::ClientSide &&
                GetCapture() != hwnd && !pointer_locked_ && cbs_.on_mouse_move) {
                POINT pt{};
                RECT rc{};
                const bool still_inside = GetCursorPos(&pt) && ScreenToClient(hwnd, &pt) &&
                                          GetClientRect(hwnd, &rc) && PtInRect(&rc, pt);
                if (!still_inside) {
                    MouseMoveEvent ev{};
                    ev.position = {-10000.0f, -10000.0f};
                    ev.delta = {};
                    ev.mods = read_modifiers();
                    cbs_.on_mouse_move(ev);
                }
            }
            break;
        }

        case WM_NCHITTEST:
            if (!is_child_ && decorations_ == WindowDecorations::ClientSide) {
                POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ScreenToClient(hwnd, &pt);
                const float border_px = std::round(5.0f * dpi_scale_);
                if (kind_ != WindowKind::PopUp && !IsZoomed(hwnd)) {
                    const bool left = pt.x >= 0 && pt.x < border_px;
                    const bool right = pt.x < phys_w_ && pt.x >= phys_w_ - border_px;
                    const bool top = pt.y >= 0 && pt.y < border_px;
                    const bool bottom = pt.y < phys_h_ && pt.y >= phys_h_ - border_px;
                    if (top && left) return HTTOPLEFT;
                    if (top && right) return HTTOPRIGHT;
                    if (bottom && left) return HTBOTTOMLEFT;
                    if (bottom && right) return HTBOTTOMRIGHT;
                    if (left) return HTLEFT;
                    if (right) return HTRIGHT;
                    if (top) return HTTOP;
                    if (bottom) return HTBOTTOM;
                }
                if (cbs_.on_window_control_test) {
                    Vec2 dip{pt.x / dpi_scale_, pt.y / dpi_scale_};
                    switch (cbs_.on_window_control_test(dip)) {
                        case WindowControlArea::Drag:     return HTCAPTION;
                        case WindowControlArea::Maximize: return HTMAXBUTTON;
                        default: break;
                    }
                }
                return HTCLIENT;
            }
            break;

        case WM_ERASEBKGND:
            return 1;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT || GetCapture() == hwnd) {
                apply_cursor();
                return TRUE;
            }
            break;

        case WM_DPICHANGED: {
            UINT new_dpi = HIWORD(wParam);
            dpi_scale_ = std::max(1.0f, static_cast<float>(new_dpi) / 96.0f);
            if (zoom_in_cursor_) { DestroyCursor(zoom_in_cursor_); zoom_in_cursor_ = nullptr; }
            if (zoom_out_cursor_) { DestroyCursor(zoom_out_cursor_); zoom_out_cursor_ = nullptr; }
            auto* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }

        case WM_SIZE: {
            const int nw = static_cast<int>(LOWORD(lParam));
            const int nh = static_cast<int>(HIWORD(lParam));
            if (wParam == SIZE_MINIMIZED || nw == 0 || nh == 0) {
                return 0;
            }
            phys_w_ = nw;
            phys_h_ = nh;
            if (cbs_.on_resize) cbs_.on_resize(phys_w_, phys_h_, dpi_scale_);
            if (cbs_.on_paint) cbs_.on_paint();
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            if (cbs_.on_paint) cbs_.on_paint();
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONDBLCLK: {
            if (should_suppress_win32_mouse(hwnd)) {
                return 0;
            }
            if (GetFocus() != hwnd) {
                SetFocus(hwnd);
            }
            Vec2 pos{GET_X_LPARAM(lParam) / dpi_scale_, GET_Y_LPARAM(lParam) / dpi_scale_};
            last_mouse_ = pos;
            has_last_mouse_ = true;
            MouseDownEvent ev{};
            ev.position = pos;
            ev.button = (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) ? MouseButton::Left
                      : (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK) ? MouseButton::Right : MouseButton::Middle;
            if (ev.button == MouseButton::Left)        held_mouse_buttons_ |= pointer_buttons::Left;
            else if (ev.button == MouseButton::Right)  held_mouse_buttons_ |= pointer_buttons::Right;
            else if (ev.button == MouseButton::Middle) held_mouse_buttons_ |= pointer_buttons::Middle;
            ev.mods = read_modifiers();
            if (cbs_.on_mouse_down) cbs_.on_mouse_down(ev);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (should_suppress_win32_mouse(hwnd)) {
                return 0;
            }
            if (!tracking_mouse_leave_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                if (TrackMouseEvent(&tme)) {
                    tracking_mouse_leave_ = true;
                }
            }
            Vec2 pos{GET_X_LPARAM(lParam) / dpi_scale_, GET_Y_LPARAM(lParam) / dpi_scale_};
            Vec2 delta{};
            if (pointer_locked_) {
                POINT cur_screen{};
                GetCursorPos(&cur_screen);
                delta = {
                    (cur_screen.x - pointer_lock_anchor_screen_.x) / dpi_scale_,
                    (cur_screen.y - pointer_lock_anchor_screen_.y) / dpi_scale_
                };
                if (cur_screen.x == pointer_lock_anchor_screen_.x &&
                    cur_screen.y == pointer_lock_anchor_screen_.y) {
                    return 0;
                }
                SetCursorPos(pointer_lock_anchor_screen_.x, pointer_lock_anchor_screen_.y);
                pos = last_mouse_;
            } else {
                delta = has_last_mouse_ ? (pos - last_mouse_) : Vec2{};
                last_mouse_ = pos;
                has_last_mouse_ = true;
            }
            MouseMoveEvent ev{};
            ev.position = pos;
            ev.delta = delta;
            ev.left_down   = (wParam & MK_LBUTTON) != 0;
            ev.right_down  = (wParam & MK_RBUTTON) != 0;
            ev.middle_down = (wParam & MK_MBUTTON) != 0;
            ev.mods = read_modifiers();
            if (cbs_.on_mouse_move) cbs_.on_mouse_move(ev);
            return 0;
        }

        case WM_MOUSELEAVE: {
            tracking_mouse_leave_ = false;
            if (GetCapture() != hwnd && !pointer_locked_ && cbs_.on_mouse_move) {
                MouseMoveEvent ev{};
                ev.position = {-10000.0f, -10000.0f};
                ev.delta = {};
                ev.mods = read_modifiers();
                cbs_.on_mouse_move(ev);
            }
            return 0;
        }

        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP: {
            if (should_suppress_win32_mouse(hwnd)) {
                return 0;
            }
            Vec2 pos{GET_X_LPARAM(lParam) / dpi_scale_, GET_Y_LPARAM(lParam) / dpi_scale_};
            MouseUpEvent ev{};
            ev.position = pos;
            ev.button = (msg == WM_LBUTTONUP) ? MouseButton::Left
                      : (msg == WM_RBUTTONUP) ? MouseButton::Right : MouseButton::Middle;
            if (ev.button == MouseButton::Left)        held_mouse_buttons_ &= ~pointer_buttons::Left;
            else if (ev.button == MouseButton::Right)  held_mouse_buttons_ &= ~pointer_buttons::Right;
            else if (ev.button == MouseButton::Middle) held_mouse_buttons_ &= ~pointer_buttons::Middle;
            ev.mods = read_modifiers();
            if (cbs_.on_mouse_up) cbs_.on_mouse_up(ev);
            return 0;
        }

        case WM_CAPTURECHANGED: {
            if (reinterpret_cast<HWND>(lParam) != hwnd && !releasing_capture_) {
                set_pointer_lock(false);
                if (held_mouse_buttons_ != 0 && cbs_.on_mouse_up) {
                    const uint32_t mask = held_mouse_buttons_;
                    held_mouse_buttons_ = 0;
                    const Modifiers mods = read_modifiers();
                    auto emit_up = [&](MouseButton btn) {
                        MouseUpEvent ev{};
                        ev.position = last_mouse_;
                        ev.button = btn;
                        ev.mods = mods;
                        cbs_.on_mouse_up(ev);
                    };
                    if (mask & pointer_buttons::Left)   emit_up(MouseButton::Left);
                    if (mask & pointer_buttons::Right)  emit_up(MouseButton::Right);
                    if (mask & pointer_buttons::Middle) emit_up(MouseButton::Middle);
                }
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            MouseWheelEvent ev{};
            ev.position = {pt.x / dpi_scale_, pt.y / dpi_scale_};
            ev.delta_y = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<float>(WHEEL_DELTA);
            ev.mods = read_modifiers();
            if (cbs_.on_mouse_wheel) cbs_.on_mouse_wheel(ev);
            return 0;
        }

        case WM_MOUSEHWHEEL: {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            MouseWheelEvent ev{};
            ev.position = {pt.x / dpi_scale_, pt.y / dpi_scale_};
            ev.delta_x = -static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<float>(WHEEL_DELTA);
            ev.mods = read_modifiers();
            if (cbs_.on_mouse_wheel) cbs_.on_mouse_wheel(ev);
            return 0;
        }

        case WM_SYSCOMMAND: {
            // Suppress Alt / F10 modal menu-bar activation (`SC_KEYMENU`), which otherwise freezes
            // cursor/stylus input inside DefWindowProcW's modal menu loop on frameless/custom windows.
            if ((wParam & 0xFFF0u) == SC_KEYMENU) {
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP: {
            KeyEvent ev{};
            ev.key_code = static_cast<uint32_t>(wParam);
            ev.pressed = (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN);
            ev.mods = read_modifiers();
            if (ev.pressed) {
                if (std::find(held_keys_.begin(), held_keys_.end(), ev.key_code) == held_keys_.end()) {
                    held_keys_.push_back(ev.key_code);
                }
            } else {
                held_keys_.erase(std::remove(held_keys_.begin(), held_keys_.end(), ev.key_code), held_keys_.end());
            }
            if (cbs_.on_key) cbs_.on_key(ev);
            if ((msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP) && wParam == VK_F4) {
                return DefWindowProcW(hwnd, msg, wParam, lParam);
            }
            return 0;
        }

        case WM_IME_STARTCOMPOSITION: {
            apply_ime_rect();
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_IME_REQUEST: {
            if (!cbs_.text_input.active()) break;
            if (wParam == IMR_QUERYCHARPOSITION && lParam != 0) {
                auto* chpos = reinterpret_cast<IMECHARPOSITION*>(lParam);
                const size_t total_bytes = cbs_.text_input.text_byte_length ? cbs_.text_input.text_byte_length() : 0;
                const std::string full_utf8 = cbs_.text_input.text_for_range
                    ? cbs_.text_input.text_for_range({0, total_bytes}, nullptr)
                    : std::string{};
                size_t base_byte = 0;
                if (cbs_.text_input.marked_text_range) {
                    if (auto mr = cbs_.text_input.marked_text_range()) base_byte = mr->min();
                    else if (cbs_.text_input.selected_text_range) {
                        if (auto sr = cbs_.text_input.selected_text_range(true)) base_byte = sr->range.min();
                    }
                }
                const size_t base_u16 = utf8_to_utf16_offset(full_utf8, base_byte);
                const size_t target_byte = utf16_to_utf8_offset(full_utf8, base_u16 + static_cast<size_t>(chpos->dwCharPos));
                Rect dip_r = ime_cursor_rect_;
                if (cbs_.text_input.bounds_for_range) {
                    if (auto br = cbs_.text_input.bounds_for_range({target_byte, target_byte})) {
                        dip_r = *br;
                    }
                }
                POINT pt_tl{
                    static_cast<LONG>(std::lround(dip_r.x * dpi_scale_)),
                    static_cast<LONG>(std::lround(dip_r.y * dpi_scale_))
                };
                ClientToScreen(hwnd, &pt_tl);
                RECT doc_rc{};
                GetClientRect(hwnd, &doc_rc);
                POINT doc_tl{doc_rc.left, doc_rc.top};
                POINT doc_br{doc_rc.right, doc_rc.bottom};
                ClientToScreen(hwnd, &doc_tl);
                ClientToScreen(hwnd, &doc_br);

                chpos->pt = pt_tl;
                chpos->cLineHeight = static_cast<UINT>(std::max<LONG>(1, static_cast<LONG>(std::lround(dip_r.h * dpi_scale_))));
                chpos->rcDocument = {doc_tl.x, doc_tl.y, doc_br.x, doc_br.y};
                return TRUE;
            }
            if (wParam == IMR_RECONVERTSTRING && cbs_.text_input.selected_text_range && cbs_.text_input.text_for_range) {
                auto sel = cbs_.text_input.selected_text_range(false);
                if (!sel.has_value() || sel->range.empty()) return 0;
                const std::string target_utf8 = cbs_.text_input.text_for_range(sel->range, nullptr);
                const std::wstring target_w = utf8_to_wide(target_utf8);
                if (target_w.empty()) return 0;
                const DWORD needed = static_cast<DWORD>(sizeof(RECONVERTSTRING) + (target_w.size() + 1) * sizeof(WCHAR));
                if (lParam == 0) {
                    return static_cast<LRESULT>(needed);
                }
                auto* rc = reinterpret_cast<RECONVERTSTRING*>(lParam);
                if (rc->dwSize < needed) return 0;
                rc->dwVersion = 0;
                rc->dwStrLen = static_cast<DWORD>(target_w.size());
                rc->dwStrOffset = static_cast<DWORD>(sizeof(RECONVERTSTRING));
                rc->dwCompStrLen = static_cast<DWORD>(target_w.size());
                rc->dwCompStrOffset = 0;
                rc->dwTargetStrLen = static_cast<DWORD>(target_w.size());
                rc->dwTargetStrOffset = 0;
                auto* dst = reinterpret_cast<WCHAR*>(reinterpret_cast<uint8_t*>(rc) + sizeof(RECONVERTSTRING));
                std::memcpy(dst, target_w.data(), (target_w.size() + 1) * sizeof(WCHAR));
                return static_cast<LRESULT>(needed);
            }
            break;
        }

        case WM_IME_COMPOSITION: {
            apply_ime_rect();
            HIMC himc = ImmGetContext(hwnd);
            if (!himc) break;

            bool consumed_result = false;
            if ((lParam & GCS_RESULTSTR) != 0 && cbs_.on_ime_composition) {
                LONG bytes = ImmGetCompositionStringW(himc, GCS_RESULTSTR, nullptr, 0);
                if (bytes > 0) {
                    std::wstring ws(static_cast<size_t>(bytes / sizeof(wchar_t)), L'\0');
                    ImmGetCompositionStringW(himc, GCS_RESULTSTR, ws.data(), static_cast<DWORD>(bytes));
                    ImeCompositionEvent ev{};
                    ev.committed_text = wide_to_utf8(ws.data(), static_cast<int>(ws.size()));
                    ev.committed = true;
                    cbs_.on_ime_composition(ev);
                    if (ev.handled) consumed_result = true;
                }
            }
            if ((lParam & GCS_COMPSTR) != 0 && cbs_.on_ime_composition) {
                LONG bytes = ImmGetCompositionStringW(himc, GCS_COMPSTR, nullptr, 0);
                std::wstring ws;
                if (bytes > 0) {
                    ws.resize(static_cast<size_t>(bytes / sizeof(wchar_t)), L'\0');
                    ImmGetCompositionStringW(himc, GCS_COMPSTR, ws.data(), static_cast<DWORD>(bytes));
                }
                LONG cursor_wchars = ImmGetCompositionStringW(himc, GCS_CURSORPOS, nullptr, 0);
                if (cursor_wchars < 0) cursor_wchars = 0;
                if (static_cast<size_t>(cursor_wchars) > ws.size()) cursor_wchars = static_cast<LONG>(ws.size());
                std::string preedit = wide_to_utf8(ws.data(), static_cast<int>(ws.size()));
                std::string prefix = wide_to_utf8(ws.data(), static_cast<int>(cursor_wchars));

                ImeCompositionEvent ev{};
                ev.preedit_text = std::move(preedit);
                ev.selection_start = prefix.size();
                ev.selection_end = prefix.size();
                ev.committed = false;
                cbs_.on_ime_composition(ev);
            }
            ImmReleaseContext(hwnd, himc);
            if (consumed_result) {
                const LPARAM remaining = lParam & ~static_cast<LPARAM>(GCS_RESULTSTR);
                if (remaining != 0) {
                    return DefWindowProcW(hwnd, msg, wParam, remaining);
                }
                return 0; // Prevent duplicate WM_IME_CHAR / WM_CHAR when on_ime_composition handled commit
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_IME_ENDCOMPOSITION: {
            if (cbs_.on_ime_composition) {
                ImeCompositionEvent ev{};
                cbs_.on_ime_composition(ev);
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_CHAR: {
            uint16_t ch = static_cast<uint16_t>(wParam);
            if (ch >= 0xD800u && ch <= 0xDBFFu) {
                pending_high_surrogate_ = ch;
                return 0;
            }
            uint32_t cp = ch;
            if (ch >= 0xDC00u && ch <= 0xDFFFu) {
                if (pending_high_surrogate_ == 0) {
                    return 0; // Drop unpaired low surrogate
                }
                cp = 0x10000u + ((static_cast<uint32_t>(pending_high_surrogate_ - 0xD800u) << 10) |
                                 static_cast<uint32_t>(ch - 0xDC00u));
                pending_high_surrogate_ = 0;
            } else {
                pending_high_surrogate_ = 0;
            }
            if (cp >= 0x20u && cp != 0x7Fu && cbs_.on_text_input) {
                TextInputEvent ev{cp, false};
                cbs_.on_text_input(ev);
            }
            return 0;
        }

        case kMsgWakeLoop:
            if (cbs_.on_wake) cbs_.on_wake();
            return 0;

        case WM_DROPFILES: {
            HDROP hdrop = reinterpret_cast<HDROP>(wParam);
            UINT count = DragQueryFileW(hdrop, 0xFFFFFFFFu, nullptr, 0);
            std::vector<std::string> paths;
            paths.reserve(count);
            for (UINT i = 0; i < count; ++i) {
                UINT len = DragQueryFileW(hdrop, i, nullptr, 0);
                if (len > 0) {
                    std::wstring buf(len + 1, L'\0');
                    DragQueryFileW(hdrop, i, buf.data(), len + 1);
                    paths.push_back(wide_to_utf8(buf.c_str(), static_cast<int>(len)));
                }
            }
            DragFinish(hdrop);
            if (!paths.empty() && cbs_.on_file_drop) {
                cbs_.on_file_drop(std::move(paths));
            }
            return 0;
        }

        case WM_TIMER:
            if (wParam == kAnimTimerId && cbs_.on_paint) {
                cbs_.on_paint();
                return 0;
            }
            break;

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            LONG frame_w = 0;
            LONG frame_h = 0;
            if (!is_child_ && decorations_ == WindowDecorations::ServerSide && kind_ != WindowKind::PopUp) {
                const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
                const DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
                const UINT dpi = GetDpiForWindow(hwnd);
                RECT fr{0, 0, 0, 0};
                if (AdjustWindowRectExForDpi(&fr, style, FALSE, ex_style, dpi > 0 ? dpi : 96u)) {
                    frame_w = fr.right - fr.left;
                    frame_h = fr.bottom - fr.top;
                }
            }
            if (min_dip_w_ > 0 || min_dip_h_ > 0) {
                if (min_dip_w_ > 0) mmi->ptMinTrackSize.x = static_cast<LONG>(std::lround(min_dip_w_ * dpi_scale_)) + frame_w;
                if (min_dip_h_ > 0) mmi->ptMinTrackSize.y = static_cast<LONG>(std::lround(min_dip_h_ * dpi_scale_)) + frame_h;
            }
            if (max_dip_w_ > 0 || max_dip_h_ > 0) {
                if (max_dip_w_ > 0) mmi->ptMaxTrackSize.x = static_cast<LONG>(std::lround(max_dip_w_ * dpi_scale_)) + frame_w;
                if (max_dip_h_ > 0) mmi->ptMaxTrackSize.y = static_cast<LONG>(std::lround(max_dip_h_ * dpi_scale_)) + frame_h;
            }
            return 0;
        }

        case WM_CANCELMODE: {
            release_held_inputs_on_focus_loss(hwnd);
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_SETFOCUS: {
            if (is_child_) {
                if (is_wintab_context_active()) {
                    if (wintab_->WTEnable) wintab_->WTEnable(wintab_->ctx, TRUE);
                    if (wintab_->WTOverlap) wintab_->WTOverlap(wintab_->ctx, TRUE);
                }
                if (cbs_.on_window_focus) cbs_.on_window_focus(true);
            }
            return 0;
        }

        case WM_KILLFOCUS: {
            release_held_inputs_on_focus_loss(hwnd);
            if (is_child_) {
                if (is_wintab_context_active()) {
                    if (wintab_->WTEnable) wintab_->WTEnable(wintab_->ctx, FALSE);
                    if (wintab_->WTOverlap) wintab_->WTOverlap(wintab_->ctx, FALSE);
                }
                if (cbs_.on_window_focus) cbs_.on_window_focus(false);
            }
            return 0;
        }

        case WM_ACTIVATE: {
            const bool active = (LOWORD(wParam) != WA_INACTIVE);
            if (!active) {
                release_held_inputs_on_focus_loss(hwnd);
            }
            if (is_wintab_context_active()) {
                if (wintab_->WTEnable) wintab_->WTEnable(wintab_->ctx, active ? TRUE : FALSE);
                if (wintab_->WTOverlap) wintab_->WTOverlap(wintab_->ctx, active ? TRUE : FALSE);
            }
            if (cbs_.on_window_focus) cbs_.on_window_focus(active);
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_CLOSE: {
            if (cbs_.on_close_requested && !cbs_.on_close_requested()) {
                return 0; // Close vetoed by application (e.g. unsaved document prompt)
            }
            open_ = false;
            set_pointer_lock(false);
            // Hide immediately so teardown (WinTab/GPU/document destruction) never looks frozen,
            // and close WinTab while `hwnd` is still valid to avoid driver IPC timeouts on dead HWNDs.
            ShowWindow(hwnd, SW_HIDE);
            wintab_.reset();
            if (timer_active_) {
                KillTimer(hwnd, kAnimTimerId);
                timer_active_ = false;
            }
            auto on_close_cb = cbs_.on_close;
            DestroyWindow(hwnd);
            // `WM_NCDESTROY` already cleared `GWLP_USERDATA` and `hwnd_`; invoke `on_close_cb` last
            // without touching `this` afterwards in case the callback destroys `Win32Window`.
            if (on_close_cb) on_close_cb();
            return 0;
        }

        case WM_DESTROY:
            open_ = false;
            return 0;

        case WM_NCDESTROY:
            set_pointer_lock(false);
            wintab_.reset();
            if (timer_active_) {
                KillTimer(hwnd, kAnimTimerId);
                timer_active_ = false;
            }
            open_ = false;
            hwnd_ = nullptr;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace prismaui

#endif // _WIN32

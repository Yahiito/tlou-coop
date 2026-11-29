// Split-screen compositor: when the plugin alternates frames between Joel's and the companion's camera,
// keep a side-by-side image (left = Joel, right = companion) and show it on every Present.
// Each frame, the centre half of the freshly rendered back buffer is copied into the matching half of a
// persistent texture, then the whole texture is copied back into the back buffer before Present.
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdint.h>
#include <stdio.h>

void coop_log(const char *fmt, ...);

volatile LONG g_splitCompose;      // 1 = compose the two views side by side (set by the SPLITSCREEN command)
volatile LONG g_splitPhase;        // which parity of Present shows the companion (latency between render and present)
volatile LONG g_splitDivider = 1;  // draw a thin dark bar between the halves
static volatile LONG present_calls, present_composed;

typedef HRESULT (STDMETHODCALLTYPE *Present_t)(IDXGISwapChain *, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE *Present1_t)(IDXGISwapChain1 *, UINT, UINT, const DXGI_PRESENT_PARAMETERS *);
static Present_t orig_Present;
typedef void (STDMETHODCALLTYPE *Exec_t)(ID3D12CommandQueue *, UINT, ID3D12CommandList *const *);
static Exec_t orig_Exec;
static ID3D12CommandQueue *volatile lastDirectQueue;
static volatile LONG exec_calls;
static void STDMETHODCALLTYPE hk_Exec(ID3D12CommandQueue *q, UINT n, ID3D12CommandList *const *l) {
    InterlockedIncrement(&exec_calls);
    D3D12_COMMAND_QUEUE_DESC d = ID3D12CommandQueue_GetDesc(q);
    if (d.Type == D3D12_COMMAND_LIST_TYPE_DIRECT) lastDirectQueue = q;
    orig_Exec(q, n, l);
}
static Present1_t orig_Present1;

#define NBUF 4
static ID3D12Device *dev;
static ID3D12CommandQueue *queue;
static ID3D12Resource *comp;          // composed image

static ID3D12CommandAllocator *alloc[NBUF];
static ID3D12GraphicsCommandList *list;
static ID3D12Fence *fence;
static UINT64 fenceVal[NBUF], fenceNext = 1;
static HANDLE fenceEvent;
static UINT compW, compH; static DXGI_FORMAT compFmt;
static unsigned ring;

static void barrier(ID3D12Resource *r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
    D3D12_RESOURCE_BARRIER br; memset(&br, 0, sizeof br);
    br.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    br.Transition.pResource = r; br.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    br.Transition.StateBefore = a; br.Transition.StateAfter = b;
    ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &br);
}

static void release_all(void) {
    if (comp) { ID3D12Resource_Release(comp); comp = NULL; }
    if (list) { ID3D12GraphicsCommandList_Release(list); list = NULL; }
    for (int i = 0; i < NBUF; i++) if (alloc[i]) { ID3D12CommandAllocator_Release(alloc[i]); alloc[i] = NULL; }
    if (fence) { ID3D12Fence_Release(fence); fence = NULL; }
}

static int setup(IDXGISwapChain *sc, ID3D12Resource *bb) {
    D3D12_RESOURCE_DESC d = ID3D12Resource_GetDesc(bb);
    if (comp && d.Width == compW && d.Height == compH && d.Format == compFmt) return 1;
    if (fence && fenceEvent) {   // wait for our previous work before rebuilding
        if (ID3D12Fence_GetCompletedValue(fence) < fenceNext - 1) { ID3D12Fence_SetEventOnCompletion(fence, fenceNext - 1, fenceEvent); WaitForSingleObject(fenceEvent, 1000); }
    }
    release_all();
    if (!queue) {
        HRESULT hq = IDXGISwapChain_GetDevice(sc, &IID_ID3D12CommandQueue, (void **)&queue);
        if (FAILED(hq) || !queue) {
            queue = lastDirectQueue;   // fall back to the game's last direct queue (Streamline wraps the swap chain)
            if (queue) ID3D12CommandQueue_AddRef(queue);
            coop_log("split: GetDevice(queue) hr=%08lx, using last direct queue %p (exec calls %ld)", hq, (void *)queue, exec_calls);
            if (!queue) return 0;
        }
        ID3D12CommandQueue_GetDevice(queue, &IID_ID3D12Device, (void **)&dev);
        if (!dev) return 0;
        D3D12_COMMAND_QUEUE_DESC qd = ID3D12CommandQueue_GetDesc(queue);
        coop_log("split: present queue %p type %d, device %p", (void *)queue, qd.Type, (void *)dev);
    }
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC cd = d; cd.Flags = D3D12_RESOURCE_FLAG_NONE; cd.Alignment = 0;
    HRESULT hr = ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &cd, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&comp);
    if (FAILED(hr)) { coop_log("split: CreateCommittedResource failed %08lx", hr); return 0; }
    for (int i = 0; i < NBUF; i++) {
        hr = ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc[i]);
        if (FAILED(hr)) { coop_log("split: CreateCommandAllocator failed %08lx", hr); return 0; }
        fenceVal[i] = 0;
    }
    hr = ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc[0], NULL, &IID_ID3D12GraphicsCommandList, (void **)&list);
    if (FAILED(hr)) { coop_log("split: CreateCommandList failed %08lx", hr); return 0; }
    ID3D12GraphicsCommandList_Close(list);
    hr = ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence);
    if (FAILED(hr)) { coop_log("split: CreateFence failed %08lx", hr); return 0; }
    if (!fenceEvent) fenceEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    fenceNext = 1;
    compW = (UINT)d.Width; compH = d.Height; compFmt = d.Format;
    coop_log("split: compositor ready %ux%u format %d", compW, compH, (int)compFmt);
    return 1;
}

static void compose(IDXGISwapChain *sc) {
    LONG n = InterlockedIncrement(&present_calls);
    if (!g_splitCompose) return;
    IDXGISwapChain3 *sc3 = NULL;
    if (FAILED(IDXGISwapChain_QueryInterface(sc, &IID_IDXGISwapChain3, (void **)&sc3)) || !sc3) return;
    UINT bi = IDXGISwapChain3_GetCurrentBackBufferIndex(sc3);
    ID3D12Resource *bb = NULL;
    IDXGISwapChain3_GetBuffer(sc3, bi, &IID_ID3D12Resource, (void **)&bb);
    IDXGISwapChain3_Release(sc3);
    if (!bb) return;
    if (!setup(sc, bb)) { ID3D12Resource_Release(bb); g_splitCompose = 0; return; }

    unsigned k = ring++ % NBUF;
    if (fenceVal[k] && ID3D12Fence_GetCompletedValue(fence) < fenceVal[k]) {
        ID3D12Fence_SetEventOnCompletion(fence, fenceVal[k], fenceEvent);
        WaitForSingleObject(fenceEvent, 100);
    }
    ID3D12CommandAllocator_Reset(alloc[k]);
    ID3D12GraphicsCommandList_Reset(list, alloc[k], NULL);

    int view = (int)((n + g_splitPhase) & 1);    // 0 = Joel (left), 1 = companion (right)
    UINT half = compW / 2, quarter = compW / 4;
    D3D12_TEXTURE_COPY_LOCATION dst, src;
    memset(&dst, 0, sizeof dst); memset(&src, 0, sizeof src);
    dst.Type = src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = comp; src.pResource = bb;
    D3D12_BOX box = { quarter, 0, 0, quarter + half, compH, 1 };

    barrier(bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12GraphicsCommandList_CopyTextureRegion(list, &dst, view ? half : 0, 0, 0, &src, &box);
    barrier(bb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    barrier(comp, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12GraphicsCommandList_CopyResource(list, bb, comp);
    barrier(comp, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    barrier(bb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT);
    if (SUCCEEDED(ID3D12GraphicsCommandList_Close(list))) {
        ID3D12CommandList *lists[1] = { (ID3D12CommandList *)list };
        ID3D12CommandQueue_ExecuteCommandLists(queue, 1, lists);
        fenceVal[k] = fenceNext++;
        ID3D12CommandQueue_Signal(queue, fence, fenceVal[k]);
        InterlockedIncrement(&present_composed);
    }
    ID3D12Resource_Release(bb);
}

static HRESULT STDMETHODCALLTYPE hk_Present(IDXGISwapChain *sc, UINT sync, UINT flags) {
    if (!(flags & DXGI_PRESENT_TEST)) compose(sc);
    return orig_Present(sc, sync, flags);
}
static HRESULT STDMETHODCALLTYPE hk_Present1(IDXGISwapChain1 *sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS *pp) {
    if (!(flags & DXGI_PRESENT_TEST)) compose((IDXGISwapChain *)sc);
    return orig_Present1(sc, sync, flags, pp);
}

void split_stats(LONG *calls, LONG *composed) { *calls = present_calls; *composed = present_composed; }

static void patch_slot(void **vt, int i, void *fn, void **orig) {
    DWORD old;
    if (vt[i] == fn) return;
    VirtualProtect(&vt[i], sizeof(void *), PAGE_EXECUTE_READWRITE, &old);
    *orig = vt[i]; vt[i] = fn;
    VirtualProtect(&vt[i], sizeof(void *), old, &old);
}

// Create a throw-away device + swap chain on a hidden window to find DXGI's swap chain vtable, then patch
// Present / Present1 in it (all swap chains of that class share the vtable).
int split_install(void) {
    static int done;
    if (done) return done > 0;
    done = -1;
    HMODULE hd3d = LoadLibraryA("d3d12.dll"), hdxgi = LoadLibraryA("dxgi.dll");
    if (!hd3d || !hdxgi) return 0;
    PFN_D3D12_CREATE_DEVICE pCreateDevice = (PFN_D3D12_CREATE_DEVICE)GetProcAddress(hd3d, "D3D12CreateDevice");
    HRESULT (WINAPI *pCreateFactory)(REFIID, void **) = (void *)GetProcAddress(hdxgi, "CreateDXGIFactory1");
    if (!pCreateDevice || !pCreateFactory) return 0;
    WNDCLASSA wc; memset(&wc, 0, sizeof wc); wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(NULL); wc.lpszClassName = "tlou-coop-dummy";
    RegisterClassA(&wc);
    HWND w = CreateWindowA(wc.lpszClassName, "", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, NULL, NULL, wc.hInstance, NULL);
    ID3D12Device *d = NULL; ID3D12CommandQueue *q = NULL; IDXGIFactory2 *f = NULL; IDXGISwapChain1 *sc = NULL;
    int ok = 0;
    if (SUCCEEDED(pCreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&d)) && d) {
        D3D12_COMMAND_QUEUE_DESC qd; memset(&qd, 0, sizeof qd); qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (SUCCEEDED(ID3D12Device_CreateCommandQueue(d, &qd, &IID_ID3D12CommandQueue, (void **)&q)) &&
            SUCCEEDED(pCreateFactory(&IID_IDXGIFactory2, (void **)&f))) {
            DXGI_SWAP_CHAIN_DESC1 sd; memset(&sd, 0, sizeof sd);
            sd.Width = 64; sd.Height = 64; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
            sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            if (SUCCEEDED(IDXGIFactory2_CreateSwapChainForHwnd(f, (IUnknown *)q, w, &sd, NULL, NULL, &sc)) && sc) {
                void **vt = *(void ***)sc;
                patch_slot(vt, 8, (void *)hk_Present, (void **)&orig_Present);
                patch_slot(vt, 22, (void *)hk_Present1, (void **)&orig_Present1);
                patch_slot(*(void ***)q, 10, (void *)hk_Exec, (void **)&orig_Exec);
                coop_log("split: Present hooked (vtable %p, Present %p, Present1 %p)", (void *)vt, (void *)orig_Present, (void *)orig_Present1);
                ok = 1;
                IDXGISwapChain1_Release(sc);
            }
        }
    }
    if (f) IDXGIFactory2_Release(f);
    if (q) ID3D12CommandQueue_Release(q);
    if (d) ID3D12Device_Release(d);
    DestroyWindow(w);
    if (!ok) coop_log("split: could not hook Present");
    done = ok ? 1 : -1;
    return ok;
}

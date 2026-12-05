// Split-screen compositor. While the plugin alternates frames between Joel's camera (even presents) and the
// companion's camera (odd presents), every Present:
//   1. copies the new back buffer into a texture,
//   2. draws it, scaled, into its half of a persistent side-by-side image (left = Joel, right = companion),
//   3. draws a thin black divider, and copies the side-by-side image back into the back buffer.
// Layout 1 (default): each half shows the whole frame at half size (letterboxed), so the HUD and subtitles stay
// visible. Layout 0: each half shows the centre of the frame at full height (no bars, but the screen edges are cut).
// When the game is paused / in a menu / loading, the plugin stops alternating and nothing is composed.
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

void coop_log(const char *fmt, ...);

volatile LONG g_splitCompose;      // compositor enabled (split screen on)
volatile LONG g_splitLive;         // the plugin is alternating cameras this frame (not paused / loading)
volatile LONG g_p2Aim;            // set by tlou_coop.c while pad 2 holds LT / L2
volatile LONG g_splitD;            // Present count minus prepared-frame count (measured in tlou_coop.c)
volatile LONG g_splitPhase;        // swap the halves if the presented frame parity is off by one
volatile LONG g_splitLayout = 0;   // 0 = full-height halves (centre of a wider frame), 1 = whole frame letterboxed
static volatile LONG present_calls, present_composed;
LONG split_presents(void) { return present_calls; }
void split_stats(LONG *calls, LONG *composed) { *calls = present_calls; *composed = present_composed; }

typedef HRESULT (STDMETHODCALLTYPE *Present_t)(IDXGISwapChain *, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE *Present1_t)(IDXGISwapChain1 *, UINT, UINT, const DXGI_PRESENT_PARAMETERS *);
typedef void (STDMETHODCALLTYPE *Exec_t)(ID3D12CommandQueue *, UINT, ID3D12CommandList *const *);
static Present_t orig_Present;
static Present1_t orig_Present1;
static Exec_t orig_Exec;
static ID3D12CommandQueue *volatile lastDirectQueue;
static volatile LONG exec_calls;

static void STDMETHODCALLTYPE hk_Exec(ID3D12CommandQueue *q, UINT n, ID3D12CommandList *const *l) {
    InterlockedIncrement(&exec_calls);
    D3D12_COMMAND_QUEUE_DESC d = ID3D12CommandQueue_GetDesc(q);
    if (d.Type == D3D12_COMMAND_LIST_TYPE_DIRECT) lastDirectQueue = q;
    orig_Exec(q, n, l);
}

#define NBUF 4
static ID3D12Device *dev;
static ID3D12CommandQueue *queue;
static ID3D12Resource *cur;           // copy of this frame's back buffer (shader input)
static ID3D12Resource *comp;          // side-by-side image (render target)
static ID3D12DescriptorHeap *rtvHeap, *srvHeap;
static ID3D12RootSignature *rootSig;
static ID3D12PipelineState *pso;
static ID3D12CommandAllocator *alloc[NBUF];
static ID3D12GraphicsCommandList *list;
static ID3D12Fence *fence;
static UINT64 fenceVal[NBUF], fenceNext = 1;
static HANDLE fenceEvent;
static UINT compW, compH; static DXGI_FORMAT compFmt;
static unsigned ring;
static int compCleared;
static ID3DBlob *vsBlob, *psBlob;

static const char *HLSL =
    "Texture2D t : register(t0); SamplerState s : register(s0);\n"
    "cbuffer C : register(b0) { float4 k; };\n"
    "struct V { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
    "V vs(uint id : SV_VertexID) { V o; float2 u = float2((id << 1) & 2, id & 2);\n"
    "  o.p = float4(u * float2(2, -2) + float2(-1, 1), 0, 1); o.uv = u * k.xy + k.zw; return o; }\n"
    "float4 ps(V i) : SV_Target { return float4(t.SampleLevel(s, i.uv, 0).rgb, 1); }\n";

static void barrier(ID3D12Resource *r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
    D3D12_RESOURCE_BARRIER br; memset(&br, 0, sizeof br);
    br.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    br.Transition.pResource = r; br.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    br.Transition.StateBefore = a; br.Transition.StateAfter = b;
    ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &br);
}

static void wait_idle(void) {
    if (fence && fenceEvent && ID3D12Fence_GetCompletedValue(fence) < fenceNext - 1) {
        ID3D12Fence_SetEventOnCompletion(fence, fenceNext - 1, fenceEvent);
        WaitForSingleObject(fenceEvent, 1000);
    }
}

static void release_targets(void) {
    if (cur) { ID3D12Resource_Release(cur); cur = NULL; }
    if (comp) { ID3D12Resource_Release(comp); comp = NULL; }
    if (pso) { ID3D12PipelineState_Release(pso); pso = NULL; }
}

static int compile_shaders(void) {
    if (vsBlob && psBlob) return 1;
    HMODULE h = LoadLibraryA("d3dcompiler_47.dll");
    pD3DCompile compile = h ? (pD3DCompile)GetProcAddress(h, "D3DCompile") : NULL;
    if (!compile) { coop_log("split: d3dcompiler_47.dll not found"); return 0; }
    ID3DBlob *err = NULL;
    if (FAILED(compile(HLSL, strlen(HLSL), "split", NULL, NULL, "vs", "vs_5_0", 0, 0, &vsBlob, &err)) ||
        FAILED(compile(HLSL, strlen(HLSL), "split", NULL, NULL, "ps", "ps_5_0", 0, 0, &psBlob, &err))) {
        coop_log("split: shader compile failed: %s", err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "?");
        return 0;
    }
    return 1;
}

static int make_root_signature(void) {
    if (rootSig) return 1;
    HMODULE h = GetModuleHandleA("d3d12.dll");
    typedef HRESULT (WINAPI *SerRS_t)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **);
    SerRS_t ser = h ? (SerRS_t)GetProcAddress(h, "D3D12SerializeRootSignature") : NULL;
    if (!ser) return 0;
    D3D12_DESCRIPTOR_RANGE range; memset(&range, 0, sizeof range);
    range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; range.NumDescriptors = 1;
    D3D12_ROOT_PARAMETER params[2]; memset(params, 0, sizeof params);
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable.NumDescriptorRanges = 1; params[0].DescriptorTable.pDescriptorRanges = &range;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants.Num32BitValues = 4;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    D3D12_STATIC_SAMPLER_DESC smp; memset(&smp, 0, sizeof smp);
    smp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    smp.MaxLOD = 0; smp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd; memset(&rd, 0, sizeof rd);
    rd.NumParameters = 2; rd.pParameters = params; rd.NumStaticSamplers = 1; rd.pStaticSamplers = &smp;
    ID3DBlob *blob = NULL, *err = NULL;
    if (FAILED(ser(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) { coop_log("split: root signature serialize failed"); return 0; }
    HRESULT hr = ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
                                                  &IID_ID3D12RootSignature, (void **)&rootSig);
    ID3D10Blob_Release(blob);
    if (FAILED(hr)) { coop_log("split: CreateRootSignature failed %08lx", hr); return 0; }
    return 1;
}

static int setup(IDXGISwapChain *sc, ID3D12Resource *bb) {
    D3D12_RESOURCE_DESC d = ID3D12Resource_GetDesc(bb);
    if (comp && d.Width == compW && d.Height == compH && d.Format == compFmt) return 1;
    wait_idle();
    release_targets();
    HRESULT hr;
    if (!queue) {
        hr = IDXGISwapChain_GetDevice(sc, &IID_ID3D12CommandQueue, (void **)&queue);
        if (FAILED(hr) || !queue) {
            queue = lastDirectQueue;   // Streamline wraps the swap chain: use the game's last direct queue
            if (queue) ID3D12CommandQueue_AddRef(queue);
            coop_log("split: using the game's direct queue %p (exec calls %ld)", (void *)queue, exec_calls);
            if (!queue) return 0;
        }
        ID3D12CommandQueue_GetDevice(queue, &IID_ID3D12Device, (void **)&dev);
        if (!dev) return 0;
        for (int i = 0; i < NBUF; i++) {
            hr = ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc[i]);
            if (FAILED(hr)) return 0;
        }
        hr = ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc[0], NULL, &IID_ID3D12GraphicsCommandList, (void **)&list);
        if (FAILED(hr)) return 0;
        ID3D12GraphicsCommandList_Close(list);
        if (FAILED(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence))) return 0;
        fenceEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
        D3D12_DESCRIPTOR_HEAP_DESC hd; memset(&hd, 0, sizeof hd);
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 1;
        if (FAILED(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&rtvHeap))) return 0;
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&srvHeap))) return 0;
        if (!compile_shaders() || !make_root_signature()) return 0;
    }
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC cd = d; cd.Alignment = 0; cd.Flags = D3D12_RESOURCE_FLAG_NONE;
    hr = ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &cd, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, NULL, &IID_ID3D12Resource, (void **)&cur);
    if (FAILED(hr)) { coop_log("split: create copy texture failed %08lx", hr); return 0; }
    cd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE cv; memset(&cv, 0, sizeof cv); cv.Format = d.Format;
    hr = ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &cd, D3D12_RESOURCE_STATE_COPY_SOURCE, &cv, &IID_ID3D12Resource, (void **)&comp);
    if (FAILED(hr)) { coop_log("split: create composition target failed %08lx (format %d)", hr, (int)d.Format); return 0; }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtvHeap);
    ID3D12Device_CreateRenderTargetView(dev, comp, NULL, rtv);
    D3D12_CPU_DESCRIPTOR_HANDLE srv = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(srvHeap);
    ID3D12Device_CreateShaderResourceView(dev, cur, NULL, srv);
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
    pd.pRootSignature = rootSig;
    pd.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer(vsBlob); pd.VS.BytecodeLength = ID3D10Blob_GetBufferSize(vsBlob);
    pd.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer(psBlob); pd.PS.BytecodeLength = ID3D10Blob_GetBufferSize(psBlob);
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask = 0xFFFFFFFF;
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pd.RasterizerState.DepthClipEnable = TRUE;
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 1; pd.RTVFormats[0] = d.Format; pd.SampleDesc.Count = 1;
    hr = ID3D12Device_CreateGraphicsPipelineState(dev, &pd, &IID_ID3D12PipelineState, (void **)&pso);
    if (FAILED(hr)) { coop_log("split: CreateGraphicsPipelineState failed %08lx (format %d)", hr, (int)d.Format); return 0; }
    compW = (UINT)d.Width; compH = d.Height; compFmt = d.Format; compCleared = 0;
    coop_log("split: compositor ready %ux%u format %d", compW, compH, (int)compFmt);
    return 1;
}

static void compose(IDXGISwapChain *sc) {
    LONG n = InterlockedIncrement(&present_calls);
    if (!g_splitCompose || !g_splitLive) return;
    { static int t; if (!t) { t = 1; coop_log("frame sync: Present thread %lu", GetCurrentThreadId()); } }
    IDXGISwapChain3 *sc3 = NULL;
    if (FAILED(IDXGISwapChain_QueryInterface(sc, &IID_IDXGISwapChain3, (void **)&sc3)) || !sc3) return;
    UINT bi = IDXGISwapChain3_GetCurrentBackBufferIndex(sc3);
    ID3D12Resource *bb = NULL;
    IDXGISwapChain3_GetBuffer(sc3, bi, &IID_ID3D12Resource, (void **)&bb);
    IDXGISwapChain3_Release(sc3);
    if (!bb) return;
    if (!setup(sc, bb)) { ID3D12Resource_Release(bb); g_splitCompose = 0; coop_log("split: compositor disabled"); return; }

    unsigned k = ring++ % NBUF;
    if (fenceVal[k] && ID3D12Fence_GetCompletedValue(fence) < fenceVal[k]) {
        ID3D12Fence_SetEventOnCompletion(fence, fenceVal[k], fenceEvent);
        WaitForSingleObject(fenceEvent, 100);
    }
    ID3D12CommandAllocator_Reset(alloc[k]);
    ID3D12GraphicsCommandList_Reset(list, alloc[k], NULL);

    int view = (int)((n - g_splitD + g_splitPhase) & 1);    // 0 = Joel (left), 1 = companion (right)
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtvHeap);

    // 1. back buffer -> cur
    barrier(bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    barrier(cur, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    ID3D12GraphicsCommandList_CopyResource(list, cur, bb);
    barrier(cur, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    barrier(bb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);

    // 2. draw cur into its half of comp
    barrier(comp, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    float black[4] = { 0, 0, 0, 1 };
    if (!compCleared) { ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv, black, 0, NULL); compCleared = 1; }
    float halfW = compW * 0.5f;
    D3D12_VIEWPORT vp; D3D12_RECT sr; float kc[4];
    if (g_splitLayout) {   // whole frame at half size, centred vertically
        vp.TopLeftX = view ? halfW : 0; vp.TopLeftY = compH * 0.25f; vp.Width = halfW; vp.Height = compH * 0.5f;
        kc[0] = 1; kc[1] = 1; kc[2] = 0; kc[3] = 0;
    } else {               // centre crop, full height
        vp.TopLeftX = view ? halfW : 0; vp.TopLeftY = 0; vp.Width = halfW; vp.Height = (float)compH;
        kc[0] = 0.5f; kc[1] = 1; kc[2] = 0.25f; kc[3] = 0;
    }
    vp.MinDepth = 0; vp.MaxDepth = 1;
    sr.left = (LONG)vp.TopLeftX; sr.top = (LONG)vp.TopLeftY; sr.right = (LONG)(vp.TopLeftX + vp.Width); sr.bottom = (LONG)(vp.TopLeftY + vp.Height);
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(list, rootSig);
    ID3D12GraphicsCommandList_SetPipelineState(list, pso);
    ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &srvHeap);
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(list, 0, ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(srvHeap));
    ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(list, 1, 4, kc, 0);
    ID3D12GraphicsCommandList_RSSetViewports(list, 1, &vp);
    ID3D12GraphicsCommandList_RSSetScissorRects(list, 1, &sr);
    ID3D12GraphicsCommandList_OMSetRenderTargets(list, 1, &rtv, FALSE, NULL);
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D12GraphicsCommandList_DrawInstanced(list, 3, 1, 0, 0);
    // divider
    LONG bar = compW / 400 + 2;
    D3D12_RECT div = { (LONG)halfW - bar, 0, (LONG)halfW + bar, (LONG)compH };
    ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv, black, 1, &div);
    if (view && g_p2Aim) {   // player 2 holds LT / L2: white cross at the centre of her half
        float white[4] = { 1, 1, 1, 1 };
        LONG cx = (LONG)(vp.TopLeftX + vp.Width * 0.5f), cy = (LONG)(vp.TopLeftY + vp.Height * 0.5f), s = compH / 90 + 4, t = compH / 540 + 1;
        D3D12_RECT cross[2] = { { cx - s, cy - t, cx + s, cy + t }, { cx - t, cy - s, cx + t, cy + s } };
        ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv, white, 2, cross);
    }

    // 3. comp -> back buffer
    barrier(comp, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12GraphicsCommandList_CopyResource(list, bb, comp);
    barrier(bb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT);

    if (SUCCEEDED(ID3D12GraphicsCommandList_Close(list))) {
        ID3D12CommandList *lists[1] = { (ID3D12CommandList *)list };
        orig_Exec(queue, 1, lists);
        fenceVal[k] = fenceNext++;
        ID3D12CommandQueue_Signal(queue, fence, fenceVal[k]);
        InterlockedIncrement(&present_composed);
    }
    ID3D12Resource_Release(bb);
}

void split_relayout(void) { compCleared = 0; }   // clear the bars again after a layout change

static HRESULT STDMETHODCALLTYPE hk_Present(IDXGISwapChain *sc, UINT sync, UINT flags) {
    if (!(flags & DXGI_PRESENT_TEST)) compose(sc);
    return orig_Present(sc, sync, flags);
}
static HRESULT STDMETHODCALLTYPE hk_Present1(IDXGISwapChain1 *sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS *pp) {
    if (!(flags & DXGI_PRESENT_TEST)) compose((IDXGISwapChain *)sc);
    return orig_Present1(sc, sync, flags, pp);
}

static void patch_slot(void **vt, int i, void *fn, void **orig) {
    DWORD old;
    if (vt[i] == fn) return;
    VirtualProtect(&vt[i], sizeof(void *), PAGE_EXECUTE_READWRITE, &old);
    *orig = vt[i]; vt[i] = fn;
    VirtualProtect(&vt[i], sizeof(void *), old, &old);
}

// A throw-away device + swap chain on a hidden window gives DXGI's swap chain vtable and D3D12's command queue
// vtable; Present / Present1 / ExecuteCommandLists are patched there (shared by every object of those classes).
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
                coop_log("split: Present hooked (vtable %p)", (void *)vt);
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

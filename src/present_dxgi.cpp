// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors

#include "always.h"
#ifdef RA2_MODERN_BUILD

#include "present_dxgi.h"
#include "gpu_render.h"
#include "mt_async_sim.h"
#include "mt_runtime.h"
#include "wwmous.h"
#include <d3d11.h>
#include <dxgi1_4.h>
#include <emmintrin.h>
#include <wrl/client.h>
#include <climits>
#include <cstring>
#include <memory>

extern WWMouseClass * _Mouse;

namespace ModernPresenter {
namespace {

using Microsoft::WRL::ComPtr;
constexpr wchar_t SurfaceDialogProperty[] = L"RA2.SurfaceDialog";
DisplayCounts Counts{};
uint64_t CurrentSubmitSeq = 0;
bool LastDisplaySkipped = false;

LRESULT CALLBACK Canvas_Procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	switch (message) {
		case WM_NCHITTEST: return HTTRANSPARENT;
		case WM_ERASEBKGND: return TRUE;
		case WM_PAINT: {
			PAINTSTRUCT paint;
			BeginPaint(window, &paint);
			Repaint();
			EndPaint(window, &paint);
			return 0;
		}
	}
	return DefWindowProcW(window, message, wparam, lparam);
}

struct Canvas {
	HWND Window = nullptr;
	SIZE Client = {};

	bool Open(HWND parent)
	{
		WNDCLASSW cls = {};
		cls.lpfnWndProc = Canvas_Procedure;
		cls.hInstance = GetModuleHandleW(nullptr);
		cls.lpszClassName = L"RA2.Presenter";
		if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
		Window = CreateWindowExW(WS_EX_NOPARENTNOTIFY | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, cls.lpszClassName,
			nullptr, WS_CHILD | WS_DISABLED | WS_CLIPSIBLINGS, 0, 0, 1, 1, parent, nullptr, cls.hInstance, nullptr);
		return Window != nullptr;
	}

	bool Position(HWND after, RECT const & client)
	{
		bool in_place = after == HWND_BOTTOM ? GetWindow(Window, GW_HWNDNEXT) == nullptr :
			GetWindow(Window, GW_HWNDPREV) == after;
		if (in_place && client.right == Client.cx && client.bottom == Client.cy) return true;
		if (!SetWindowPos(Window, after, 0, 0, client.right, client.bottom, SWP_NOACTIVATE | SWP_SHOWWINDOW)) return false;
		Client = {client.right, client.bottom};
		return true;
	}

	void Close()
	{
		if (Window) DestroyWindow(Window);
		Window = nullptr;
		Client = {};
	}
};

// Keep native child windows above the renderer. Owner-drawn child dialogs instead
// provide the input geometry for pixels already in the frame.
HWND Canvas_Position(HWND parent, HWND canvas)
{
	HWND previous = HWND_TOP;
	for (HWND sibling = GetTopWindow(parent); sibling; sibling = GetWindow(sibling, GW_HWNDNEXT)) {
		if (sibling == canvas) continue;
		if (IsWindowVisible(sibling) && GetPropW(sibling, SurfaceDialogProperty)) return previous;
		previous = sibling;
	}
	return HWND_BOTTOM;
}

bool Fits_Surface(int width, int height, int pitch, int bytes_per_pixel)
{
	if (width <= 0 || height <= 0) return false;
	int64_t stride = pitch < 0 ? -int64_t(pitch) : pitch;
	int64_t row = int64_t(width) * bytes_per_pixel;
	return stride >= row && stride * (height - 1) + row <= PTRDIFF_MAX;
}

bool Open_Adapter(HMODULE dxgi, ComPtr<IDXGIFactory1> & factory, ComPtr<IDXGIAdapter1> & adapter)
{
	if (!dxgi) return false;
	auto create = reinterpret_cast<decltype(&CreateDXGIFactory1)>(GetProcAddress(dxgi, "CreateDXGIFactory1"));
	return create && SUCCEEDED(create(IID_PPV_ARGS(factory.GetAddressOf()))) &&
		SUCCEEDED(factory->EnumAdapters1(0, adapter.GetAddressOf()));
}

uint64_t Adapter_Memory(IDXGIAdapter1 * adapter)
{
	if (!adapter) return 0;
	ComPtr<IDXGIAdapter3> modern;
	DXGI_QUERY_VIDEO_MEMORY_INFO memory = {};
	if (SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(modern.GetAddressOf()))) &&
		SUCCEEDED(modern->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memory)) && memory.Budget) {
		return memory.Budget;
	}
	DXGI_ADAPTER_DESC1 desc = {};
	if (FAILED(adapter->GetDesc1(&desc))) return 0;
	return desc.DedicatedVideoMemory ? desc.DedicatedVideoMemory : desc.SharedSystemMemory;
}

struct TrackedSwapChain {
	ComPtr<IDXGISwapChain> Ptr;
	struct ArrowProxy {
		IDXGISwapChain * Raw;
		HRESULT Present(UINT sync, UINT flags) const
		{
			HRESULT const hr = Raw->Present(sync, flags);
			if (hr == DXGI_STATUS_OCCLUDED) {
				LastDisplaySkipped = true;
			}
			return hr;
		}
		HRESULT GetBuffer(UINT buf, REFIID riid, void ** surface) const { return Raw->GetBuffer(buf, riid, surface); }
		HRESULT ResizeBuffers(UINT count, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) const
		{
			return Raw->ResizeBuffers(count, w, h, fmt, flags);
		}
	};
	IDXGISwapChain ** GetAddressOf() { return Ptr.GetAddressOf(); }
	void Reset() { Ptr.Reset(); }
	explicit operator bool() const { return Ptr != nullptr; }
	ArrowProxy const * operator->() const
	{
		Proxy.Raw = Ptr.Get();
		return &Proxy;
	}
private:
	mutable ArrowProxy Proxy{nullptr};
};

struct DxgiOutput {
	HMODULE D3D11 = nullptr;
	HMODULE DXGI = nullptr;
	Canvas Target;
	SwapEffect Effect = SwapEffect::None;
	ComPtr<IDXGIAdapter1> Adapter;
	ComPtr<ID3D11Device> Device;
	ComPtr<ID3D11DeviceContext> Context;
	TrackedSwapChain Chain;
	ComPtr<ID3D11Texture2D> Buffer;
	ComPtr<ID3D11RenderTargetView> View;
	GPURender Renderer;
	bool ShadersReady = false, ShaderFailed = false, UploadPending = true;

	bool Open(HWND window, int width, int height)
	{
		DXGI = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		D3D11 = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		ComPtr<IDXGIFactory1> factory;
		if (!D3D11 || !Open_Adapter(DXGI, factory, Adapter)) return false;
		auto create = reinterpret_cast<decltype(&D3D11CreateDevice)>(GetProcAddress(D3D11, "D3D11CreateDevice"));
		if (!create || FAILED(create(Adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
			nullptr, 0, D3D11_SDK_VERSION, Device.GetAddressOf(), nullptr, Context.GetAddressOf()))) return false;

		// A flip HWND cannot resume GDI painting after its first flip. Keep the game HWND available for DIB fallback.
		if (!Target.Open(window)) return false;

		DXGI_SWAP_CHAIN_DESC desc = {};
		desc.BufferDesc.Width = width;
		desc.BufferDesc.Height = height;
		desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.OutputWindow = Target.Window;
		desc.Windowed = TRUE;
		for (auto effect : {DXGI_SWAP_EFFECT_FLIP_DISCARD, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, DXGI_SWAP_EFFECT_DISCARD}) {
			desc.SwapEffect = effect;
			desc.BufferCount = effect == DXGI_SWAP_EFFECT_DISCARD ? 1 : 2;
			if (SUCCEEDED(factory->CreateSwapChain(Device.Get(), &desc, Chain.GetAddressOf()))) {
				if (effect == DXGI_SWAP_EFFECT_FLIP_DISCARD) Effect = SwapEffect::FlipDiscard;
				else if (effect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL) Effect = SwapEffect::FlipSequential;
				else Effect = SwapEffect::Discard;
				break;
			}
		}
		if (!Chain || FAILED(Chain->GetBuffer(0, IID_PPV_ARGS(Buffer.GetAddressOf())))) return false;
		factory->MakeWindowAssociation(window, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
		return true;
	}

	void Release_Swap_Chain_Resources()
	{
		if (Context) Context->OMSetRenderTargets(0, nullptr, nullptr);
		View.Reset();
		Buffer.Reset();
		UploadPending = true;
	}

	bool Resize(int width, int height)
	{
		Release_Swap_Chain_Resources();
		ShaderFailed = false;
		return SUCCEEDED(Chain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0)) &&
			SUCCEEDED(Chain->GetBuffer(0, IID_PPV_ARGS(Buffer.GetAddressOf())));
	}

	bool Draw_GPU();
	bool Display(HWND after, RECT const & client);
	bool Device_Lost() const { return Device && FAILED(Device->GetDeviceRemovedReason()); }

	void Close()
	{
		Release_Swap_Chain_Resources();
		Renderer.Reset();
		ShadersReady = ShaderFailed = false;
		Chain.Reset();
		if (Context) {
			Context->ClearState();
			Context->Flush();
		}
		Context.Reset();
		Device.Reset();
		Adapter.Reset();
		Target.Close();
		Effect = SwapEffect::None;
		if (D3D11) FreeLibrary(D3D11);
		if (DXGI) FreeLibrary(DXGI);
		D3D11 = DXGI = nullptr;
	}
};

DxgiOutput Output;
Canvas GdiCanvas;
HWND Window;
Backend Active;
int Width, Height;
std::unique_ptr<uint32_t[]> Scene;
std::unique_ptr<uint16_t[]> Packed;
void const * PrimaryPixels;
int PrimaryPitch;
bool UsingPrimary;
RECT SceneDirty{}, CursorArea{};
bool FrameReady, RepaintPending;
unsigned BatchDepth;
CursorHook Cursor;
bool Busy, ShutdownPending;

void const * Active_RGB565() { return UsingPrimary ? PrimaryPixels : Packed.get(); }
int Active_Pitch() { return UsingPrimary ? PrimaryPitch : Width * 2; }

void Copy_To_Packed(void const * rgb565, int pitch, RECT const & area)
{
	int rows = area.bottom - area.top;
	int columns = area.right - area.left;
	if (rows <= 0 || columns <= 0) return;
	auto bytes = static_cast<uint8_t const *>(rgb565);
	size_t row_bytes = size_t(columns) * 2;
	if (rows >= 32 && int64_t(rows) * columns >= 131072 &&
		MTRuntime::Is_Render_Pool_Active() && !MTRuntime::In_Parallel_Region() && MTRuntime::Render_Worker_Count() > 1) {
		int const chunks = min(rows / 16, MTRuntime::Render_Worker_Count() * 2);
		if (area.left == 0 && area.right == Width && pitch == Width * 2) {
			MTRuntime::Render_Parallel_For(chunks, 1, [&](int c0, int c1, int) {
				int const y0 = area.top + static_cast<int>((int64_t(c0) * rows) / chunks);
				int const y1 = area.top + static_cast<int>((int64_t(c1) * rows) / chunks);
				memcpy(Packed.get() + ptrdiff_t(y0) * Width, bytes + ptrdiff_t(y0) * pitch,
					size_t(y1 - y0) * pitch);
			});
		} else {
			MTRuntime::Render_Parallel_For(chunks, 1, [&](int c0, int c1, int) {
				int const y0 = area.top + static_cast<int>((int64_t(c0) * rows) / chunks);
				int const y1 = area.top + static_cast<int>((int64_t(c1) * rows) / chunks);
				for (int y = y0; y < y1; ++y) {
					memcpy(Packed.get() + ptrdiff_t(y) * Width + area.left,
						bytes + ptrdiff_t(y) * pitch + area.left * 2, row_bytes);
				}
			});
		}
	} else if (area.left == 0 && area.right == Width && pitch == Width * 2) {
		memcpy(Packed.get() + ptrdiff_t(area.top) * Width, bytes + ptrdiff_t(area.top) * pitch,
			size_t(rows) * pitch);
	} else {
		for (int y = area.top; y < area.bottom; ++y) {
			memcpy(Packed.get() + ptrdiff_t(y) * Width + area.left,
				bytes + ptrdiff_t(y) * pitch + area.left * 2, row_bytes);
		}
	}
	Counts.PackedCopyBytes += uint64_t(rows) * row_bytes;
}

void Materialize_Packed()
{
	if (!UsingPrimary) return;
	if (Packed && PrimaryPixels && Width > 0 && Height > 0) {
		Copy_To_Packed(PrimaryPixels, PrimaryPitch, RECT{0, 0, Width, Height});
	}
	UsingPrimary = false;
}

void Invalidate_Cursor()
{
	UnionRect(&SceneDirty, &SceneDirty, &CursorArea);
	CursorArea = {};
}

void Composite_Cursor()
{
	Invalidate_Cursor();
	if (!Cursor || !_Mouse || !_Mouse->Is_Captured() || _Mouse->Is_Hidden()) return;
	RECT frame{0, 0, Width, Height};
	Rect bounds = _Mouse->Matching_Rect();
	RECT cursor{bounds.X, bounds.Y, bounds.X + bounds.Width, bounds.Y + bounds.Height};
	if (!IntersectRect(&CursorArea, &frame, &cursor)) return;
	Convert_RGB565(Active_RGB565(), Active_Pitch(), Scene.get(), Width * 4, Width, Height, &CursorArea);
	Counts.CursorPixelsSaved += uint64_t(CursorArea.right - CursorArea.left) * (CursorArea.bottom - CursorArea.top);
	Cursor(Scene.get(), Width, Height);
}

uint32_t const * Materialize_Scene()
{
	if (IsRectEmpty(&SceneDirty)) return Scene.get();
	auto expand = [](RECT rect) {
		if (IsRectEmpty(&rect)) return;
		Convert_RGB565(Active_RGB565(), Active_Pitch(), Scene.get(), Width * 4, Width, Height, &rect);
		Counts.CpuScenePixels += uint64_t(rect.right - rect.left) * (rect.bottom - rect.top);
	};
	RECT overlap{};
	// Preserve the composited cursor while expanding the dirty background for readback or GDI.
	if (IntersectRect(&overlap, &SceneDirty, &CursorArea)) {
		expand({SceneDirty.left, SceneDirty.top, SceneDirty.right, overlap.top});
		expand({SceneDirty.left, overlap.top, overlap.left, overlap.bottom});
		expand({overlap.right, overlap.top, SceneDirty.right, overlap.bottom});
		expand({SceneDirty.left, overlap.bottom, SceneDirty.right, SceneDirty.bottom});
	} else {
		expand(SceneDirty);
	}
	SceneDirty = {};
	return Scene.get();
}

bool DxgiOutput::Draw_GPU()
{
	if (!ShadersReady) {
		if (!Renderer.Initialize(Device.Get(), Context.Get())) return false;
		ShadersReady = true;
	}
	if (!View && FAILED(Device->CreateRenderTargetView(Buffer.Get(), nullptr, View.GetAddressOf()))) return false;
	if (UploadPending) {
		if (!Renderer.Upload_Surface(Active_RGB565(), Active_Pitch(), Width, Height)) return false;
		UploadPending = false;
		++Counts.TextureUploads;
		Counts.RGB565UploadBytes += uint64_t(Width) * Height * 2;
	}
	if (IsRectEmpty(&CursorArea)) return Renderer.Draw_Surface(View.Get());
	auto patch = Scene.get() + ptrdiff_t(CursorArea.top) * Width + CursorArea.left;
	if (!Renderer.Draw_Surface(View.Get(), &CursorArea, patch, Width * 4)) return false;
	Counts.CursorUploadBytes += uint64_t(CursorArea.right - CursorArea.left) * (CursorArea.bottom - CursorArea.top) * 4;
	return true;
}

bool DxgiOutput::Display(HWND after, RECT const & client)
{
	LastDisplaySkipped = false;
	if (!Target.Position(after, client)) return false;
	if (Chain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
		++Counts.OccludedPresents;
	} else {
		bool use_gpu = GPURender::Is_Enabled() && !ShaderFailed;
		if (use_gpu && !Draw_GPU()) {
			ShadersReady = false;
			ShaderFailed = true;
			Renderer.Reset();
			UploadPending = true;
			use_gpu = false;
		}
		if (!use_gpu) {
			Context->OMSetRenderTargets(0, nullptr, nullptr);
			Context->UpdateSubresource(Buffer.Get(), 0, nullptr, Materialize_Scene(), Width * 4, 0);
			++Counts.TextureUploads;
			Counts.BGRAUploadBytes += uint64_t(Width) * Height * 4;
		}
	}
	++Counts.SwapChainPresents;
	return SUCCEEDED(Chain->Present(0, 0));
}

void Release_Presenter()
{
	bool const had_pending = FrameReady || RepaintPending;
	Active = Backend::None;
	FrameReady = RepaintPending = false;
	if (had_pending) {
		MTSimHost::Notify_Presenter_Pending_Canceled();
	}
	Output.Close();
	GdiCanvas.Close();
	Scene.reset();
	Packed.reset();
	PrimaryPixels = nullptr;
	PrimaryPitch = 0;
	UsingPrimary = false;
	SceneDirty = CursorArea = {};
	Width = Height = 0;
	Window = nullptr;
}

// Window creation, resize and swap-chain teardown can synchronously dispatch window messages.
struct PresenterOperation {
	PresenterOperation() { Busy = true; }
	~PresenterOperation()
	{
		if (ShutdownPending) {
			ShutdownPending = false;
			Release_Presenter();
		}
		Busy = false;
	}
};

bool Resize_Frame(int width, int height)
{
	if (width == Width && height == Height) return true;
	size_t count = size_t(width) * height;
	std::unique_ptr<uint32_t[]> scene(new (std::nothrow) uint32_t[count]);
	std::unique_ptr<uint16_t[]> packed(new (std::nothrow) uint16_t[count]);
	if (!scene || !packed) return false;
	if (Active == Backend::DXGI && !Output.Resize(width, height)) {
		bool retry = Output.Device_Lost();
		Output.Close();
		if (!retry || !Output.Open(Window, width, height)) {
			Output.Close();
			Active = Backend::GDI;
		}
	}
	Scene = std::move(scene);
	Packed = std::move(packed);
	PrimaryPixels = nullptr;
	PrimaryPitch = 0;
	UsingPrimary = false;
	SceneDirty = CursorArea = {};
	bool const had_pending = FrameReady || RepaintPending;
	FrameReady = RepaintPending = false;
	if (had_pending) {
		MTSimHost::Notify_Presenter_Pending_Canceled();
	}
	Width = width;
	Height = height;
	return !ShutdownPending;
}

void Clear_Menu_Margins(RECT const & draw, RECT const & client)
{
	if (draw.right < client.right || draw.bottom < client.bottom) {
		HDC dc = GetDC(Window);
		if (dc) {
			HBRUSH black = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
			RECT right{draw.right, 0, client.right, client.bottom};
			RECT bottom{0, draw.bottom, min(draw.right, client.right), client.bottom};
			if (!IsRectEmpty(&right)) FillRect(dc, &right, black);
			if (!IsRectEmpty(&bottom)) FillRect(dc, &bottom, black);
			ReleaseDC(Window, dc);
		}
	}
}

bool Display_Frame()
{
	LastDisplaySkipped = false;
	++Counts.Frames;
	if (!Window) return true;
	RECT client;
	if (!GetClientRect(Window, &client)) return false;
	if (IsRectEmpty(&client) || IsIconic(Window)) {
		LastDisplaySkipped = true;
		return true;
	}
	HWND after = Canvas_Position(Window, Active == Backend::DXGI ? Output.Target.Window : GdiCanvas.Window);
	RECT draw = after == HWND_BOTTOM ? client : RECT{0, 0, Width, Height};
	if (Active == Backend::DXGI) {
		bool displayed = Output.Display(after, draw);
		if (!displayed && Output.Device_Lost()) {
			Output.Close();
			displayed = Output.Open(Window, Width, Height) && Output.Display(after, draw);
		}
		if (displayed) {
			Clear_Menu_Margins(draw, client);
			return true;
		}
		Active = Backend::GDI;
		LastDisplaySkipped = false;
		Output.Close();
	}
	HWND target = Window;
	if (after != HWND_BOTTOM || GdiCanvas.Window) {
		if (!GdiCanvas.Window && !GdiCanvas.Open(Window)) return false;
		if (!GdiCanvas.Position(after, draw)) return false;
		target = GdiCanvas.Window;
	}
	Clear_Menu_Margins(draw, client);
	HDC dc = GetDC(target);
	if (!dc) return false;
	RECT clip;
	if (GetClipBox(dc, &clip) == NULLREGION) {
		LastDisplaySkipped = true;
		ReleaseDC(target, dc);
		return true;
	}
	BITMAPINFO dib = {};
	dib.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	dib.bmiHeader.biWidth = Width;
	dib.bmiHeader.biHeight = -Height;
	dib.bmiHeader.biPlanes = 1;
	dib.bmiHeader.biBitCount = 32;
	dib.bmiHeader.biCompression = BI_RGB;
	int rows = StretchDIBits(dc, 0, 0, draw.right, draw.bottom, 0, 0, Width, Height,
		Materialize_Scene(), &dib, DIB_RGB_COLORS, SRCCOPY);
	ReleaseDC(target, dc);
	return rows != GDI_ERROR && rows != 0;
}

void Convert_Rows(void const * src, int src_pitch, void * dst, int dst_pitch,
	int left, int right, int top, int bottom)
{
	const __m128i mask5 = _mm_set1_epi16(31), mask6 = _mm_set1_epi16(63);
	const __m128i scale5 = _mm_set1_epi16(527), scale6 = _mm_set1_epi16(259);
	const __m128i round5 = _mm_set1_epi16(23), round6 = _mm_set1_epi16(33);
	for (int y = top; y < bottom; ++y) {
		auto in = static_cast<uint8_t const *>(src) + ptrdiff_t(y) * src_pitch;
		auto out = static_cast<uint8_t *>(dst) + ptrdiff_t(y) * dst_pitch;
		int x = left;
		for (; x <= right - 8; x += 8) {
			__m128i p = _mm_loadu_si128(reinterpret_cast<__m128i const *>(in + x * 2));
			__m128i r = _mm_srli_epi16(p, 11);
			__m128i g = _mm_and_si128(_mm_srli_epi16(p, 5), mask6);
			__m128i b = _mm_and_si128(p, mask5);
			r = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(r, scale5), round5), 6);
			g = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(g, scale6), round6), 6);
			b = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(b, scale5), round5), 6);
			__m128i bg = _mm_or_si128(b, _mm_slli_epi16(g, 8));
			__m128i ra = _mm_or_si128(r, _mm_set1_epi16(-256));
			_mm_storeu_si128(reinterpret_cast<__m128i *>(out + x * 4), _mm_unpacklo_epi16(bg, ra));
			_mm_storeu_si128(reinterpret_cast<__m128i *>(out + x * 4 + 16), _mm_unpackhi_epi16(bg, ra));
		}
		for (; x < right; ++x) {
			uint16_t pixel;
			memcpy(&pixel, in + x * 2, sizeof(pixel));
			uint32_t bgra = Expand_RGB565(pixel);
			memcpy(out + x * 4, &bgra, sizeof(bgra));
		}
	}
}

}

void Convert_RGB565(void const * src, int src_pitch, void * dst, int dst_pitch, int width, int height, RECT const * dirty)
{
	if (!src || !dst || !Fits_Surface(width, height, src_pitch, 2) || !Fits_Surface(width, height, dst_pitch, 4)) return;
	RECT clip{0, 0, width, height};
	if (dirty && !IntersectRect(&clip, &clip, dirty)) return;
	int rows = clip.bottom - clip.top;
	int columns = clip.right - clip.left;
	if (int64_t(rows) * columns >= 131072 && MTRuntime::Is_Render_Pool_Active()) {
		int const workers = max(1, MTRuntime::Render_Worker_Count());
		if (rows == 1) {
			int const chunks = min(max(1, columns / 32768), workers * 4);
			MTRuntime::Render_Parallel_For(chunks, 1, [&](int c0, int c1, int) {
				int const x0 = clip.left + static_cast<int>((int64_t(c0) * columns) / chunks);
				int const x1 = clip.left + static_cast<int>((int64_t(c1) * columns) / chunks);
				Convert_Rows(src, src_pitch, dst, dst_pitch, x0, x1, clip.top, clip.bottom);
			});
			return;
		}
		int const grain = max(1, min(32, 32768 / columns));
		int const chunks = min(max(1, (rows + grain - 1) / grain), workers * 4);
		MTRuntime::Render_Parallel_For(chunks, 1, [&](int c0, int c1, int) {
			int const y0 = clip.top + static_cast<int>((int64_t(c0) * rows) / chunks);
			int const y1 = clip.top + static_cast<int>((int64_t(c1) * rows) / chunks);
			Convert_Rows(src, src_pitch, dst, dst_pitch, clip.left, clip.right, y0, y1);
		});
	} else {
		Convert_Rows(src, src_pitch, dst, dst_pitch, clip.left, clip.right, clip.top, clip.bottom);
	}
}

FrameBatch::FrameBatch() { ++BatchDepth; }

FrameBatch::~FrameBatch()
{
	if (--BatchDepth == 0 && RepaintPending) {
		RepaintPending = false;
		Repaint();
	}
}

DisplayCounts Display_Counts() { return Counts; }

bool Initialize(HWND window, int width, int height, bool force_gdi)
{
	if (Busy || (window && !IsWindow(window))) return false;
	if (width <= 0 || width > INT_MAX / 4 || height <= 0 || int64_t(width) * height > PTRDIFF_MAX / 4) return false;
	PresenterOperation operation;
	if (Active != Backend::None && Window == window && (!window || (force_gdi && Active == Backend::GDI) ||
		(!force_gdi && Active == Backend::DXGI))) return Resize_Frame(width, height);
	Release_Presenter();
	Window = window;
	Active = window ? Backend::GDI : Backend::Offscreen;
	if (!Resize_Frame(width, height)) {
		Release_Presenter();
		return false;
	}
	if (window && !force_gdi) {
		if (Output.Open(window, width, height)) Active = Backend::DXGI;
		else Output.Close();
	}
	return !ShutdownPending;
}

bool Resize(int width, int height)
{
	if (Busy || Active == Backend::None || width <= 0 || width > INT_MAX / 4 || height <= 0 ||
		int64_t(width) * height > PTRDIFF_MAX / 4) return false;
	PresenterOperation operation;
	return Resize_Frame(width, height);
}

void Shutdown()
{
	Cursor = nullptr;
	if (Active == Backend::None) return;
	if (Busy) {
		ShutdownPending = true;
		return;
	}
	PresenterOperation operation;
	Release_Presenter();
}

void Bind_Primary(void const * rgb565, int pitch)
{
	if (Busy || Active == Backend::None || !rgb565 || !Fits_Surface(Width, Height, pitch, 2)) return;
	if (PrimaryPixels == rgb565 && PrimaryPitch == pitch) return;
	if (UsingPrimary) {
		if (FrameReady) Materialize_Packed();
		else UsingPrimary = false;
	}
	PrimaryPixels = rgb565;
	PrimaryPitch = pitch;
}

void Unbind_Primary(void const * rgb565)
{
	if (!rgb565 || PrimaryPixels != rgb565) return;
	if (UsingPrimary && FrameReady) Materialize_Packed();
	PrimaryPixels = nullptr;
	PrimaryPitch = 0;
	UsingPrimary = false;
}

bool Present(void const * rgb565, int pitch, RECT const * dirty)
{
	if (!Packed || !rgb565 || Busy || !Fits_Surface(Width, Height, pitch, 2)) return false;
	Invalidate_Cursor();
	RECT area{0, 0, Width, Height};
	bool const full_dirty = !FrameReady || !dirty;
	if (full_dirty || IntersectRect(&area, &area, dirty)) {
		bool const is_full = full_dirty ||
			(area.left == 0 && area.top == 0 && area.right == Width && area.bottom == Height);
		if (rgb565 == PrimaryPixels && pitch == PrimaryPitch && (UsingPrimary || is_full)) {
			UsingPrimary = true;
		} else {
			if (UsingPrimary) {
				if (is_full) UsingPrimary = false;
				else Materialize_Packed();
			}
			Copy_To_Packed(rgb565, pitch, area);
		}
		Output.UploadPending = true;
		UnionRect(&SceneDirty, &SceneDirty, &area);
	}
	FrameReady = true;
	++CurrentSubmitSeq;
	bool const submitted_full = full_dirty ||
		(area.left == 0 && area.top == 0 && area.right == Width && area.bottom == Height);
	MTSimHost::Notify_Presenter_Frame_Submitted(
		CurrentSubmitSeq, area.left, area.top, area.right, area.bottom, submitted_full);
	return Repaint();
}

bool Repaint()
{
	if (Busy) {
		return false;
	}
	if (!FrameReady) {
		MTSimHost::Notify_Presenter_Pending_Canceled();
		return false;
	}
	if (BatchDepth) {
		RepaintPending = true;
		MTSimHost::Notify_Presenter_Batch_Queued(CurrentSubmitSeq);
		return true;
	}
	PresenterOperation operation;
	Composite_Cursor();
	bool const ok = !ShutdownPending && Display_Frame() && !ShutdownPending;
	MTSimHost::Notify_Presenter_Flush_Result(CurrentSubmitSeq, ok, ok && LastDisplaySkipped);
	return ok;
}

void Set_Cursor_Hook(CursorHook hook) { Cursor = hook; }
void Set_Surface_Dialog(HWND dialog, bool enabled)
{
	if (enabled) SetPropW(dialog, SurfaceDialogProperty, reinterpret_cast<HANDLE>(1));
	else RemovePropW(dialog, SurfaceDialogProperty);
}
bool Is_Surface_Dialog(HWND dialog)
{
	return GetPropW(dialog, SurfaceDialogProperty) != nullptr;
}
bool Uses_Native_Menu_Pixels(HWND parent)
{
	return parent && Canvas_Position(parent, nullptr) != HWND_BOTTOM;
}
SIZE Surface_Dialog_Size(HWND parent)
{
	SIZE size{};
	for (HWND child = GetTopWindow(parent); child; child = GetWindow(child, GW_HWNDNEXT)) {
		RECT rect;
		if (Is_Surface_Dialog(child) && GetWindowRect(child, &rect)) {
			size.cx = max(size.cx, rect.right - rect.left);
			size.cy = max(size.cy, rect.bottom - rect.top);
		}
	}
	return size;
}
Backend Active_Backend() { return Active; }
SwapEffect Active_Swap_Effect() { return Output.Effect; }
uint32_t const * Pixels()
{
	return FrameReady ? Materialize_Scene() : nullptr;
}

uint64_t Video_Memory()
{
	uint64_t bytes = Adapter_Memory(Output.Adapter.Get());
	if (!bytes && !Output.Adapter) {
		HMODULE dxgi = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (dxgi) {
			{
				ComPtr<IDXGIFactory1> factory;
				ComPtr<IDXGIAdapter1> adapter;
				if (Open_Adapter(dxgi, factory, adapter)) bytes = Adapter_Memory(adapter.Get());
			}
			FreeLibrary(dxgi);
		}
	}
	if (bytes) return bytes;
	MEMORYSTATUSEX memory = {sizeof(memory)};
	return GlobalMemoryStatusEx(&memory) ? memory.ullTotalPhys : 0;
}

uint32_t Clamp_Video_Memory(uint64_t bytes)
{
	return bytes > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(bytes);
}

}

#endif

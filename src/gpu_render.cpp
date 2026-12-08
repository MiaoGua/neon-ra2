// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "gpu_render.h"
#include "ini.h"
#include "mt_runtime.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <new>

namespace {
using Microsoft::WRL::ComPtr;
std::atomic<bool> Enabled{true};

constexpr char Shaders[] = R"hlsl(
cbuffer DrawConstants : register(b0) {
	int4 cursor;
	float2 targetSize;
	float2 padding;
};
Texture2D<uint> indices : register(t0);
Texture2D<float4> cursorPixels : register(t1);
Texture2D<uint> palette : register(t2);
Texture2D<float4> previousBGRA : register(t3);
Texture2D<uint> previous565 : register(t4);

float4 expand565(uint p) {
	uint3 c = uint3(p >> 11, (p >> 5) & 63, p & 31);
	c = (c * 255u + uint3(15,31,15)) / uint3(31,63,31);
	return float4(c,255) / 255.0;
}

float4 surfaceVS(uint id : SV_VertexID) : SV_Position {
	float2 corner = float2((id << 1) & 2, id & 2);
	return float4(corner * float2(2,-2) + float2(-1,1), 0, 1);
}
float4 surfacePS(float4 position : SV_Position) : SV_Target {
	int2 xy = int2(position.xy);
	if (all(xy >= cursor.xy) && all(xy < cursor.zw))
		return cursorPixels.Load(int3(xy - cursor.xy, 0));
	return expand565(indices.Load(int3(xy, 0)));
}

struct Instance {
	int4 dst : DST;
	int4 uv : TEXCOORD0;
	uint4 material : COLOR0;
	float z : DEPTH0;
};
struct Sprite {
	float4 position : SV_Position;
	nointerpolation int4 dst : TEXCOORD0;
	nointerpolation int4 uv : TEXCOORD1;
	nointerpolation uint4 material : TEXCOORD2;
};
Sprite spriteVS(Instance i, uint id : SV_VertexID) {
	Sprite s;
	float2 corner = float2(id & 1, id >> 1);
	float2 p = lerp(float2(i.dst.xy), float2(i.dst.zw), corner);
	s.position = float4(p / targetSize * float2(2,-2) + float2(-1,1), i.z, 1);
	s.dst = i.dst;
	s.uv = i.uv;
	s.material = i.material;
	return s;
}
uint spriteIndex(Sprite s) {
	uint2 offset = uint2(int2(s.position.xy) - s.dst.xy);
	uint2 srcSize = uint2(s.uv.zw - s.uv.xy);
	uint2 dstSize = uint2(s.dst.zw - s.dst.xy);
	if (any(srcSize != dstSize)) offset = offset * srcSize / dstSize;
	return indices.Load(int3(s.uv.xy + int2(offset),0));
}
uint palette565(Sprite s, uint index) {
	uint p = palette.Load(int3(index, s.material.x + s.material.y, 0));
	if ((s.material.w & 1) != 0)
		p = ((p >> 1) & 0x7bef) + ((s.material.z >> 1) & 0x7bef);
	return p;
}
uint spritePS565(Sprite s) : SV_Target {
	uint index = spriteIndex(s);
	if (index == 0) discard;
	if ((s.material.w & 2) != 0)
		return (previous565.Load(int3(s.position.xy,0)) >> 1) & 0x7bef;
	return palette565(s,index);
}
float4 spritePSBGRA(Sprite s) : SV_Target {
	uint index = spriteIndex(s);
	if (index == 0) discard;
	uint p = palette565(s,index);
	if ((s.material.w & 2) != 0) {
		uint3 rgb = uint3(previousBGRA.Load(int3(s.position.xy,0)).rgb * 255.0 + 0.5);
		uint old = ((rgb.r >> 3) << 11) | ((rgb.g >> 2) << 5) | (rgb.b >> 3);
		p = (old >> 1) & 0x7bef;
	}
	return expand565(p);
}
)hlsl";

struct Compiler {
	HMODULE Library = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	decltype(&D3DCompile) Compile = Library ?
		reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(Library, "D3DCompile")) : nullptr;

	~Compiler() { if (Library) FreeLibrary(Library); }

	ComPtr<ID3DBlob> Build(char const * entry, char const * profile) const
	{
		ComPtr<ID3DBlob> code, errors;
		if (!Compile || FAILED(Compile(Shaders, sizeof(Shaders) - 1, nullptr, nullptr, nullptr, entry, profile,
			D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors))) {
			if (errors) OutputDebugStringA(static_cast<char const *>(errors->GetBufferPointer()));
			return {};
		}
		return code;
	}
};

struct Texture {
	ComPtr<ID3D11Texture2D> Resource;
	ComPtr<ID3D11ShaderResourceView> View;
	UINT Width = 0, Height = 0;
	DXGI_FORMAT Format = DXGI_FORMAT_UNKNOWN;

	bool Ensure(ID3D11Device * device, UINT width, UINT height, DXGI_FORMAT format, bool dynamic)
	{
		if (Width == width && Height == height && Format == format) return true;
		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = width;
		desc.Height = height;
		desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
		desc.Format = format;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		desc.Usage = dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
		desc.CPUAccessFlags = dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
		Texture replacement;
		if (FAILED(device->CreateTexture2D(&desc, nullptr, &replacement.Resource)) ||
			FAILED(device->CreateShaderResourceView(replacement.Resource.Get(), nullptr, &replacement.View))) return false;
		replacement.Width = width;
		replacement.Height = height;
		replacement.Format = format;
		*this = std::move(replacement);
		return true;
	}
};

struct Constants {
	RECT Cursor{};
	float TargetSize[2]{};
	float Padding[2]{};
};
static_assert(sizeof(Constants) == 32);

bool Fits_Image(int width, int height, int pitch, int bpp)
{
	if (width <= 0 || height <= 0 || width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
		height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) return false;
	int64_t stride = pitch < 0 ? -int64_t(pitch) : pitch;
	int64_t row = int64_t(width) * bpp;
	return stride >= row && stride * (height - 1) + row <= PTRDIFF_MAX;
}

struct TargetInfo {
	ComPtr<ID3D11Texture2D> Texture;
	D3D11_TEXTURE2D_DESC Desc{};

	bool Open(ID3D11RenderTargetView * target, ID3D11Device * device)
	{
		if (!target) return false;
		ComPtr<ID3D11Device> owner;
		target->GetDevice(&owner);
		if (owner.Get() != device) return false;
		D3D11_RENDER_TARGET_VIEW_DESC view{};
		target->GetDesc(&view);
		if (view.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D || view.Texture2D.MipSlice != 0) return false;
		ComPtr<ID3D11Resource> resource;
		target->GetResource(&resource);
		if (FAILED(resource.As(&Texture))) return false;
		Texture->GetDesc(&Desc);
		return Desc.Format == view.Format && Desc.SampleDesc.Count == 1 &&
			(Desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM || Desc.Format == DXGI_FORMAT_R16_UINT);
	}

	bool Accepts_Depth(ID3D11DepthStencilView * depth, ID3D11Device * device) const
	{
		if (!depth) return true;
		ComPtr<ID3D11Device> owner;
		depth->GetDevice(&owner);
		if (owner.Get() != device) return false;
		D3D11_DEPTH_STENCIL_VIEW_DESC view{};
		depth->GetDesc(&view);
		if (view.ViewDimension != D3D11_DSV_DIMENSION_TEXTURE2D || (view.Flags & D3D11_DSV_READ_ONLY_DEPTH)) return false;
		ComPtr<ID3D11Resource> resource;
		ComPtr<ID3D11Texture2D> texture;
		depth->GetResource(&resource);
		if (FAILED(resource.As(&texture))) return false;
		D3D11_TEXTURE2D_DESC desc{};
		texture->GetDesc(&desc);
		return desc.SampleDesc.Count == 1 && std::max(1u, desc.Width >> view.Texture2D.MipSlice) == Desc.Width &&
			std::max(1u, desc.Height >> view.Texture2D.MipSlice) == Desc.Height;
	}
};

bool Valid_Instance(GPUSpriteInstance const & item, Texture const & atlas, UINT rows)
{
	auto const & uv = item.uvRect;
	auto const & dst = item.dstRect;
	constexpr LONG limit = D3D11_VIEWPORT_BOUNDS_MAX;
	return dst.left < dst.right && dst.top < dst.bottom && dst.left >= -limit && dst.top >= -limit &&
		dst.right <= limit && dst.bottom <= limit && uv.left >= 0 && uv.top >= 0 &&
		uv.left < uv.right && uv.top < uv.bottom && uv.right <= LONG(atlas.Width) && uv.bottom <= LONG(atlas.Height) &&
		item.paletteRow < rows && item.brightness < rows - item.paletteRow && item.tint <= 0xffff &&
		(item.flags & ~(GPU_SPRITE_TINT | GPU_SPRITE_SHADOW)) == 0 && item.zValue >= 0 && item.zValue <= 1;
}
}

struct GPURender::State {
	ComPtr<ID3D11Device> Device;
	ComPtr<ID3D11DeviceContext> Context;
	ComPtr<ID3D11VertexShader> SurfaceVS, SpriteVS;
	ComPtr<ID3D11PixelShader> SurfacePS, SpritePS565, SpritePSBGRA;
	ComPtr<ID3D11InputLayout> Layout;
	ComPtr<ID3D11RasterizerState> Rasterizer;
	ComPtr<ID3D11DepthStencilState> Depth, NoDepth;
	ComPtr<ID3D11Buffer> Uniforms, Instances;
	UINT InstanceCapacity = 0;
	Texture Frame, Patch, Atlas, Palette, Previous;
	bool FrameValid = false;

	bool Build_Shaders()
	{
		Compiler compiler;
		auto vs = compiler.Build("surfaceVS", "vs_4_0");
		auto quad = compiler.Build("spriteVS", "vs_4_0");
		if (!vs || !quad ||
			FAILED(Device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &SurfaceVS)) ||
			FAILED(Device->CreateVertexShader(quad->GetBufferPointer(), quad->GetBufferSize(), nullptr, &SpriteVS))) return false;
		D3D11_INPUT_ELEMENT_DESC layout[] = {
			{"DST", 0, DXGI_FORMAT_R32G32B32A32_SINT, 0, offsetof(GPUSpriteInstance, dstRect), D3D11_INPUT_PER_INSTANCE_DATA, 1},
			{"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_SINT, 0, offsetof(GPUSpriteInstance, uvRect), D3D11_INPUT_PER_INSTANCE_DATA, 1},
			{"COLOR", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0, offsetof(GPUSpriteInstance, paletteRow), D3D11_INPUT_PER_INSTANCE_DATA, 1},
			{"DEPTH", 0, DXGI_FORMAT_R32_FLOAT, 0, offsetof(GPUSpriteInstance, zValue), D3D11_INPUT_PER_INSTANCE_DATA, 1}
		};
		if (FAILED(Device->CreateInputLayout(layout, ARRAYSIZE(layout), quad->GetBufferPointer(), quad->GetBufferSize(), &Layout))) return false;
		auto pixel = [&](char const * entry, ComPtr<ID3D11PixelShader> & shader) {
			auto code = compiler.Build(entry, "ps_4_0");
			return code && SUCCEEDED(Device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &shader));
		};
		return pixel("surfacePS", SurfacePS) && pixel("spritePS565", SpritePS565) && pixel("spritePSBGRA", SpritePSBGRA);
	}

	bool Build_States()
	{
		D3D11_RASTERIZER_DESC raster{};
		raster.FillMode = D3D11_FILL_SOLID;
		raster.CullMode = D3D11_CULL_NONE;
		raster.DepthClipEnable = raster.ScissorEnable = TRUE;
		D3D11_BUFFER_DESC cb{};
		cb.ByteWidth = sizeof(Constants);
		cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		D3D11_DEPTH_STENCIL_DESC z{};
		z.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
		z.DepthFunc = D3D11_COMPARISON_LESS;
		if (FAILED(Device->CreateRasterizerState(&raster, &Rasterizer)) ||
			FAILED(Device->CreateBuffer(&cb, nullptr, &Uniforms)) || FAILED(Device->CreateDepthStencilState(&z, &NoDepth))) return false;
		z.DepthEnable = TRUE;
		z.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		return SUCCEEDED(Device->CreateDepthStencilState(&z, &Depth));
	}

	bool Upload(Texture & texture, void const * pixels, int pitch, int width, int height, DXGI_FORMAT format, int bpp)
	{
		if (!pixels || !Fits_Image(width, height, pitch, bpp) || !texture.Ensure(Device.Get(), width, height, format, true)) return false;
		D3D11_MAPPED_SUBRESOURCE mapped{};
		if (FAILED(Context->Map(texture.Resource.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
			texture = {};
			return false;
		}
		auto src = static_cast<uint8_t const *>(pixels);
		auto dst = static_cast<uint8_t *>(mapped.pData);
		size_t row = size_t(width) * bpp;
		bool const contiguous = pitch > 0 && size_t(pitch) == row && mapped.RowPitch == row;
		if (height >= 64 && size_t(height) * row >= 524288 &&
			MTRuntime::Is_Render_Pool_Active() && !MTRuntime::In_Parallel_Region() && MTRuntime::Render_Worker_Count() > 1) {
			int const chunks = std::min(height / 32, MTRuntime::Render_Worker_Count());
			if (contiguous) {
				MTRuntime::Render_Parallel_For(chunks, 1, [&](int c0, int c1, int) {
					int const y0 = static_cast<int>((int64_t(c0) * height) / chunks);
					int const y1 = static_cast<int>((int64_t(c1) * height) / chunks);
					std::memcpy(dst + size_t(y0) * row, src + size_t(y0) * row, size_t(y1 - y0) * row);
				});
			} else {
				MTRuntime::Render_Parallel_For(chunks, 1, [&](int c0, int c1, int) {
					int const y0 = static_cast<int>((int64_t(c0) * height) / chunks);
					int const y1 = static_cast<int>((int64_t(c1) * height) / chunks);
					for (int y = y0; y < y1; ++y) {
						std::memcpy(dst + size_t(y) * mapped.RowPitch, src + ptrdiff_t(y) * pitch, row);
					}
				});
			}
		} else if (contiguous) {
			std::memcpy(dst, src, row * height);
		} else {
			for (int y = 0; y < height; ++y) {
				std::memcpy(dst + size_t(y) * mapped.RowPitch, src + ptrdiff_t(y) * pitch, row);
			}
		}
		Context->Unmap(texture.Resource.Get(), 0);
		return true;
	}

	bool Upload_Instances(std::span<GPUSpriteInstance const> items)
	{
		if (items.size() > UINT_MAX / sizeof(GPUSpriteInstance)) return false;
		if (items.size() > InstanceCapacity) {
			UINT count = std::max(64u, static_cast<UINT>(items.size()));
			D3D11_BUFFER_DESC desc{};
			desc.ByteWidth = count * sizeof(GPUSpriteInstance);
			desc.Usage = D3D11_USAGE_DYNAMIC;
			desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			ComPtr<ID3D11Buffer> buffer;
			if (FAILED(Device->CreateBuffer(&desc, nullptr, &buffer))) return false;
			Instances = std::move(buffer);
			InstanceCapacity = count;
		}
		D3D11_MAPPED_SUBRESOURCE mapped{};
		if (FAILED(Context->Map(Instances.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
		std::memcpy(mapped.pData, items.data(), items.size_bytes());
		Context->Unmap(Instances.Get(), 0);
		return true;
	}

	void Begin(UINT width, UINT height, RECT const & scissor, RECT const & cursor, ID3D11DepthStencilView * depth)
	{
		Constants constants{cursor, {float(width), float(height)}, {}};
		Context->UpdateSubresource(Uniforms.Get(), 0, nullptr, &constants, 0, 0);
		Context->VSSetConstantBuffers(0, 1, Uniforms.GetAddressOf());
		Context->PSSetConstantBuffers(0, 1, Uniforms.GetAddressOf());
		D3D11_VIEWPORT vp{0, 0, float(width), float(height), 0, 1};
		Context->RSSetViewports(1, &vp);
		Context->RSSetState(Rasterizer.Get());
		Context->RSSetScissorRects(1, &scissor);
		Context->OMSetBlendState(nullptr, nullptr, UINT_MAX);
		Context->OMSetDepthStencilState(depth ? Depth.Get() : NoDepth.Get(), 0);
		Context->GSSetShader(nullptr, nullptr, 0);
		Context->HSSetShader(nullptr, nullptr, 0);
		Context->DSSetShader(nullptr, nullptr, 0);
	}

	void End()
	{
		ID3D11ShaderResourceView * empty[5]{};
		Context->PSSetShaderResources(0, ARRAYSIZE(empty), empty);
		Context->OMSetRenderTargets(0, nullptr, nullptr);
	}
};

GPURender::GPURender() = default;
GPURender::~GPURender() = default;

void GPURender::Configure_From_INI(INIClass const & ini)
{
	Set_Enabled(ini.Get_Bool("MultiThreading", "EnableGpuRender", true));
}

void GPURender::Set_Enabled(bool enabled) { Enabled.store(enabled, std::memory_order_relaxed); }
bool GPURender::Is_Enabled() { return Enabled.load(std::memory_order_relaxed); }

bool GPURender::Initialize(ID3D11Device * device, ID3D11DeviceContext * context)
{
	Reset();
	if (!Is_Enabled() || !device || !context || device->GetFeatureLevel() < D3D_FEATURE_LEVEL_10_0) return false;
	std::unique_ptr<State> state(new (std::nothrow) State);
	if (!state) return false;
	context->GetDevice(&state->Device);
	if (state->Device.Get() != device || context->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
	state->Context = context;
	if (!state->Build_Shaders() || !state->Build_States()) return false;
	Data = std::move(state);
	return true;
}

void GPURender::Reset() { Data.reset(); }

bool GPURender::Upload_Surface(void const * rgb565, int pitch, int width, int height)
{
	if (!Data || !Is_Enabled()) return false;
	Data->FrameValid = Data->Upload(Data->Frame, rgb565, pitch, width, height, DXGI_FORMAT_R16_UINT, 2);
	return Data->FrameValid;
}

bool GPURender::Draw_Surface(ID3D11RenderTargetView * target, RECT const * cursorRect, void const * cursorBGRA, int cursorPitch)
{
	if (!Data || !Is_Enabled() || !Data->FrameValid) return false;
	State & s = *Data;
	TargetInfo info;
	if (!info.Open(target, s.Device.Get()) || info.Desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM ||
		info.Desc.Width != s.Frame.Width || info.Desc.Height != s.Frame.Height) return false;
	RECT full{0, 0, LONG(s.Frame.Width), LONG(s.Frame.Height)};
	RECT cursor{};
	if (cursorRect && !IsRectEmpty(cursorRect)) {
		cursor = *cursorRect;
		if (cursor.left < 0 || cursor.top < 0 || cursor.right > full.right || cursor.bottom > full.bottom ||
			!s.Upload(s.Patch, cursorBGRA, cursorPitch, cursor.right - cursor.left, cursor.bottom - cursor.top,
				DXGI_FORMAT_B8G8R8A8_UNORM, 4)) return false;
	}
	s.Begin(s.Frame.Width, s.Frame.Height, full, cursor, nullptr);
	s.Context->IASetInputLayout(nullptr);
	s.Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	s.Context->VSSetShader(s.SurfaceVS.Get(), nullptr, 0);
	s.Context->PSSetShader(s.SurfacePS.Get(), nullptr, 0);
	ID3D11ShaderResourceView * inputs[] = {s.Frame.View.Get(), s.Patch.View.Get()};
	s.Context->PSSetShaderResources(0, ARRAYSIZE(inputs), inputs);
	s.Context->OMSetRenderTargets(1, &target, nullptr);
	s.Context->Draw(3, 0);
	s.End();
	return true;
}

bool GPURender::Upload_Atlas(uint8_t const * indices, int pitch, int width, int height)
{
	return Data && Is_Enabled() && Data->Upload(Data->Atlas, indices, pitch, width, height, DXGI_FORMAT_R8_UINT, 1);
}

bool GPURender::Upload_Palette(uint16_t const * colors, int pitch, int rows)
{
	return Data && Is_Enabled() && Data->Upload(Data->Palette, colors, pitch, 256, rows, DXGI_FORMAT_R16_UINT, 2);
}

bool GPURender::Draw_Sprites(ID3D11RenderTargetView * target, std::span<GPUSpriteInstance const> instances,
	RECT const * clip, ID3D11DepthStencilView * depth)
{
	if (!Data || !Is_Enabled()) return false;
	State & s = *Data;
	TargetInfo info;
	if (!info.Open(target, s.Device.Get()) || !info.Accepts_Depth(depth, s.Device.Get()) || !s.Atlas.View || !s.Palette.View) return false;
	RECT scissor{0, 0, LONG(info.Desc.Width), LONG(info.Desc.Height)};
	if (instances.empty() || (clip && !IntersectRect(&scissor, &scissor, clip))) return true;
	bool shadow = false;
	for (auto const & item : instances) {
		if (!Valid_Instance(item, s.Atlas, s.Palette.Height)) return false;
		shadow |= (item.flags & GPU_SPRITE_SHADOW) != 0;
	}
	if (shadow && !s.Previous.Ensure(s.Device.Get(), info.Desc.Width, info.Desc.Height, info.Desc.Format, false)) return false;
	if (!s.Upload_Instances(instances)) return false;
	bool const bgra = info.Desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM;
	s.Begin(info.Desc.Width, info.Desc.Height, scissor, {}, depth);
	s.Context->IASetInputLayout(s.Layout.Get());
	s.Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	s.Context->VSSetShader(s.SpriteVS.Get(), nullptr, 0);
	s.Context->PSSetShader(bgra ? s.SpritePSBGRA.Get() : s.SpritePS565.Get(), nullptr, 0);
	s.Context->PSSetShaderResources(0, 1, s.Atlas.View.GetAddressOf());
	s.Context->PSSetShaderResources(2, 1, s.Palette.View.GetAddressOf());
	s.Context->OMSetRenderTargets(1, &target, depth);
	UINT stride = sizeof(GPUSpriteInstance);
	UINT first = 0;
	while (first < instances.size()) {
		UINT end = first + 1;
		if (instances[first].flags & GPU_SPRITE_SHADOW) {
			RECT region;
			if (!IntersectRect(&region, &scissor, &instances[first].dstRect)) {
				first = end;
				continue;
			}
			D3D11_BOX box{UINT(region.left), UINT(region.top), 0, UINT(region.right), UINT(region.bottom), 1};
			ID3D11ShaderResourceView * empty = nullptr;
			UINT slot = bgra ? 3 : 4;
			s.Context->PSSetShaderResources(slot, 1, &empty);
			s.Context->OMSetRenderTargets(0, nullptr, nullptr);
			s.Context->CopySubresourceRegion(s.Previous.Resource.Get(), 0, box.left, box.top, 0, info.Texture.Get(), 0, &box);
			s.Context->PSSetShaderResources(slot, 1, s.Previous.View.GetAddressOf());
			s.Context->OMSetRenderTargets(1, &target, depth);
		} else {
			while (end < instances.size() && !(instances[end].flags & GPU_SPRITE_SHADOW)) ++end;
		}
		UINT offset = first * stride;
		s.Context->IASetVertexBuffers(0, 1, s.Instances.GetAddressOf(), &stride, &offset);
		s.Context->DrawInstanced(4, end - first, 0, 0);
		first = end;
	}
	s.End();
	return true;
}

#endif

// See video_d3d11.hpp.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "video_d3d11.hpp"
#include "native_gpu.hpp"
#include "duel_engine.hpp"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>

namespace kaidan::gpu::video {
namespace {
using Microsoft::WRL::ComPtr;

// video.cpp's kVS/kFS. The OpenGL pass puts the planes' first row (the top of
// the picture) in the target's first row; Direct3D's first row is its top, so
// v runs from 0 at the top here and the target is in the same row order.
const char* kShaders = R"(
cbuffer Params : register(b0) { float4 uOff; float4 uCol0; float4 uCol1; float4 uCol2; };
struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VOut Vs(uint id : SV_VertexID) {
  // One triangle over the target: (-1,-1), (3,-1), (-1,3), as on OpenGL.
  float2 a = float2(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0);
  VOut o;
  o.uv = float2(a.x * 0.5 + 0.5, 0.5 - a.y * 0.5);
  o.pos = float4(a, 0.0, 1.0);
  return o;
}
Texture2D<float> tY : register(t0);
Texture2D<float> tU : register(t1);
Texture2D<float> tV : register(t2);
SamplerState sLin : register(s0);
float4 Ps(VOut i) : SV_Target {
  float3 yuv = float3(tY.Sample(sLin, i.uv), tU.Sample(sLin, i.uv), tV.Sample(sLin, i.uv)) - uOff.xyz;
  float3 rgb = uCol0.xyz * yuv.x + uCol1.xyz * yuv.y + uCol2.xyz * yuv.z;
  return float4(saturate(rgb), 1.0);
}
)";

struct Params { float off[4], col0[4], col1[4], col2[4]; };

// Shared by every clip: compiled once per device.
struct Pass {
    ID3D11Device* device = nullptr;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> opaque;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> noDepth;
} pass;

bool EnsurePass() {
    ID3D11Device* dev = Device();
    if (!dev) return false;
    if (pass.device == dev && pass.ps) return true;
    pass = Pass{};
    auto compile = [](const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
        ComPtr<ID3DBlob> errors;
        if (SUCCEEDED(D3DCompile(kShaders, std::strlen(kShaders), "video", nullptr, nullptr, entry, target,
                                 D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &errors)))
            return true;
        engine::DebugLog("[video] %s shader failed: %s\n", entry,
            errors ? static_cast<const char*>(errors->GetBufferPointer()) : "?");
        return false;
    };
    ComPtr<ID3DBlob> vb, pb;
    if (!compile("Vs", "vs_4_0", vb) || !compile("Ps", "ps_4_0", pb)) return false;
    bool ok = SUCCEEDED(dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &pass.vs)) &&
              SUCCEEDED(dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &pass.ps));
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ok = ok && SUCCEEDED(dev->CreateSamplerState(&sd, &pass.sampler));
    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bd, &pass.opaque));
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ok = ok && SUCCEEDED(dev->CreateRasterizerState(&rd, &pass.raster));
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    dd.StencilReadMask = dd.StencilWriteMask = 0xFF;
    ok = ok && SUCCEEDED(dev->CreateDepthStencilState(&dd, &pass.noDepth));
    if (!ok) { pass = Pass{}; return false; }
    pass.device = dev;
    return true;
}
}

struct Yuv {
    int w = 0, h = 0, cw = 0, ch = 0;
    ComPtr<ID3D11Texture2D> plane[3];
    ComPtr<ID3D11ShaderResourceView> view[3];
    ComPtr<ID3D11Buffer> params;
    Params uploaded{};
    bool paramsSet = false;
    unsigned target = 0;
};

Yuv* Create(int w, int h) {
    ID3D11Device* dev = Device();
    if (!dev || w <= 0 || h <= 0 || !EnsurePass()) return nullptr;
    Yuv* y = new Yuv;
    y->w = w; y->h = h; y->cw = (w + 1) / 2; y->ch = (h + 1) / 2;
    bool ok = true;
    for (int i = 0; i < 3 && ok; ++i) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = UINT(i == 0 ? w : y->cw);
        td.Height = UINT(i == 0 ? h : y->ch);
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ok = SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &y->plane[i])) &&
             SUCCEEDED(dev->CreateShaderResourceView(y->plane[i].Get(), nullptr, &y->view[i]));
    }
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(Params);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &y->params));
    y->target = ok ? TexCreateTarget(w, h) : 0;
    if (!y->target) { delete y; return nullptr; }
    return y;
}

unsigned Target(const Yuv* y) { return y ? y->target : 0; }

bool Convert(Yuv* y, const unsigned char* const planes[3], const int pitch[3],
             const float off[3], const float mat[9]) {
    ID3D11DeviceContext* ctx = Context();
    ID3D11RenderTargetView* rtv = y ? TexTarget(y->target) : nullptr;
    if (!ctx || !rtv || !pass.ps) return false;
    for (int i = 0; i < 3; ++i)
        ctx->UpdateSubresource(y->plane[i].Get(), 0, nullptr, planes[i], UINT(pitch[i]), 0);
    const Params p{{off[0], off[1], off[2], 0},
                   {mat[0], mat[1], mat[2], 0}, {mat[3], mat[4], mat[5], 0}, {mat[6], mat[7], mat[8], 0}};
    if (!y->paramsSet || std::memcmp(&p, &y->uploaded, sizeof(p)) != 0) {
        ctx->UpdateSubresource(y->params.Get(), 0, nullptr, &p, 0, 0);
        y->uploaded = p;
        y->paramsSet = true;
    }
    // This runs while a screen builds its frame, outside ImGui's renderer: put
    // back what it changes that the next ImGui draw does not set itself.
    ComPtr<ID3D11RenderTargetView> prevRtv;
    ComPtr<ID3D11DepthStencilView> prevDsv;
    ctx->OMGetRenderTargets(1, &prevRtv, &prevDsv);
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    const D3D11_VIEWPORT vp{0, 0, float(y->w), float(y->h), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(pass.raster.Get());
    ctx->OMSetBlendState(pass.opaque.Get(), nullptr, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(pass.noDepth.Get(), 0);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(pass.vs.Get(), nullptr, 0);
    ctx->PSSetShader(pass.ps.Get(), nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, y->params.GetAddressOf());
    ID3D11ShaderResourceView* views[3] = {y->view[0].Get(), y->view[1].Get(), y->view[2].Get()};
    ctx->PSSetShaderResources(0, 3, views);
    ctx->PSSetSamplers(0, 1, pass.sampler.GetAddressOf());
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* none[3] = {nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0, 3, none);
    ctx->OMSetRenderTargets(1, prevRtv.GetAddressOf(), prevDsv.Get());
    return true;
}

void Destroy(Yuv* y) { delete y; }
}

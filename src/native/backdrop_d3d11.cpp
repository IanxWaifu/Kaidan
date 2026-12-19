// See backdrop_d3d11.hpp. Each shader below is the GLSL of the same name in
// ui/menu_bg.cpp, translated; the comments there explain the arithmetic.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "backdrop_d3d11.hpp"
#include "native_gpu.hpp"
#include "duel_engine.hpp"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <vector>

namespace kaidan::gpu::backdrop {
namespace {
using Microsoft::WRL::ComPtr;

const char* kShaders = R"(
cbuffer Params : register(b0) {
  float4 uRect;      // target rectangle, display units
  float4 uDisplay;   // display w, h, unused, framebuffer height
  float uGp; float uMargin; float uScale; float uCrackBias;
  float uEmberBias; float3 uPad;
};
// Design space (3840x2160) to clip space. Direct3D's clip y points up and its
// rows run top-down, so y is negated exactly as OpenGL's bottom-up path does.
float4 ToClip(float2 d) {
  float2 px = uRect.xy + d / float2(3840.0, 2160.0) * (uRect.zw - uRect.xy);
  float2 n = px / uDisplay.xy * 2.0 - 1.0;
  return float4(n.x, -n.y, 0.0, 1.0);
}

struct BgOut { float4 pos : SV_Position; float2 d : TEXCOORD0; };
BgOut VsBg(float2 aD : POSITION) {
  BgOut o; o.d = aD; o.pos = ToClip(aD); return o;
}
Texture2D tNoise : register(t0);
SamplerState sNoise : register(s0);
float3 g1(float t) {
  float3 c0 = float3(21.0, 13.0, 14.0) / 255.0, c1 = float3(17.0, 11.0, 12.0) / 255.0;
  float3 c2 = float3(12.0, 7.0, 8.0) / 255.0;
  t = max(t, 0.0);
  if (t < 0.40) return lerp(c0, c1, t / 0.40);
  return lerp(c1, c2, (t - 0.40) / 0.32);
}
float4 g2(float t) {
  float4 s0 = float4(100.0, 14.0, 20.0, 0.0), s1 = float4(70.0, 9.0, 14.0, 0.14);
  s0.rgb /= 255.0; s1.rgb /= 255.0;
  return lerp(s0, s1, max(t, 0.0) / 0.85);
}
float4 PsBg(BgOut i) : SV_Target {
  float2 p = i.d / 1000.0;
  float2 c0 = float2(1.920, 2.160 * 0.46); float r0 = 2.160 * 0.14;
  float2 c1 = float2(1.920, 1.080);        float r1 = 3.840 * 0.95;
  float2 cd = c1 - c0; float dr = r1 - r0; float2 pd = p - c0;
  float A = dot(cd, cd) - dr * dr;
  float B = dot(pd, cd) + r0 * dr;
  float C = dot(pd, pd) - r0 * r0;
  float s = sqrt(max(B * B - A * C, 0.0));
  float w = (B - s) / A;
  float3 c = g1(w);
  float d2 = length(p - float2(1.920, 1.080));
  float4 s2 = g2((d2 - 2.160 * 0.38) / (3.840 * 0.70 - 2.160 * 0.38));
  c = c * (1.0 - s2.a) + s2.rgb * s2.a;
  float n = tNoise.Sample(sNoise, i.d / 128.0).r;
  float3 ov = 2.0 * c * n;
  float ga = 9.0 / 255.0;
  c = c * (1.0 - ga) + ov * ga;
  // The dither is keyed to bottom-up pixel coordinates, as OpenGL's are.
  float2 fc = i.pos.xy;
  fc.y = uDisplay.w - fc.y;
  float dz = frac(52.9829189 * frac(dot(fc, float2(0.06711056, 0.00583715))));
  c += (dz - 0.5) / 255.0;
  return float4(c, 1.0);
}

struct CrIn {
  float2 aCenter : POSITION; float2 aOff : TEXCOORD0; int4 aLocalI : TEXCOORD1;
  float3 aAnim : TEXCOORD2; uint inst : SV_InstanceID;
};
struct CrOut { float4 pos : SV_Position; float2 local : TEXCOORD0; float hw : TEXCOORD1; float3 col : TEXCOORD2; };
CrOut VsCrack(CrIn i) {
  CrOut o;
  float4 aLocal = float4(i.aLocalI);
  int L = int(i.inst);
  float hw = L == 0 ? 6.0 : (L == 1 ? 2.4 : 1.0);
  float3 col = L == 0 ? float3(226.0, 12.0, 10.0) : (L == 1 ? float3(226.0, 46.0, 36.0) : float3(255.0, 104.0, 83.0));
  float k = L == 0 ? 0.09 : (L == 1 ? 0.24 : 0.5);
  float w = hw + uMargin;
  float2 d = i.aCenter + i.aOff * w;
  o.local = aLocal.xy * w;
  o.hw = hw;
  const float TAU = 6.283185307179586;
  float pulse = 0.60 + 0.40 * sin(TAU * aLocal.z * uGp + i.aAnim.x);
  float flick = 0.85 + 0.15 * sin(TAU * aLocal.w * uGp + i.aAnim.y);
  float a = i.aAnim.z * pulse * flick;
  float al = floor(a * k * 1000.0 + 0.5) / 1000.0;
  float a8 = floor(al * 255.0 + 0.5);
  o.col = floor(col * a8 / 255.0 + 0.5);
  o.pos = a8 == 0.0 ? float4(2.0, 2.0, 2.0, 1.0) : ToClip(d);
  return o;
}
float4 PsCrack(CrOut i) : SV_Target {
  float d4 = length(i.local);
  float fp = 1.0 / uScale;
  float reach = (5.0 / 12.0) * fp + 0.501;
  if (d4 > i.hw + reach) discard;
  if (d4 + reach < i.hw) return float4(floor(i.col + 0.5) / 255.0 + uCrackBias, 1.0);
  float3 acc = float3(0.0, 0.0, 0.0);
  [unroll] for (int k = 0; k < 6; ++k) {
    float dd = abs(d4 + ((float(k) + 0.5) / 6.0 - 0.5) * fp);
    float cov = clamp(min(dd + 0.5, i.hw) - max(dd - 0.5, -i.hw), 0.0, 1.0);
    float c8 = floor(cov * 255.0 + 0.5);
    acc += floor(i.col * c8 / 255.0 + 0.5);
  }
  acc /= 6.0;
  if (max(acc.r, max(acc.g, acc.b)) <= 0.0) discard;
  return float4(acc / 255.0 + uCrackBias, 1.0);
}

struct EmIn {
  float2 corner : POSITION;
  float4 p0 : TEXCOORD0; float4 p1 : TEXCOORD1; float4 p2 : TEXCOORD2; float4 p3 : TEXCOORD3;
};
struct EmOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float a : TEXCOORD1; };
EmOut VsEmber(EmIn i) {
  EmOut o;
  const float TAU = 6.283185307179586;
  float x = i.p0.z * uGp + i.p0.w;
  float u = x - floor(x);                      // GLSL mod(x, 1.0)
  float fi = i.p2.w, fs = i.p3.x;
  float a = u < fi ? u / fi : (u > fs ? max(0.0, (1.0 - u) / (1.0 - fs)) : 1.0);
  a *= i.p3.z;
  o.a = a;
  o.uv = i.corner + 0.5;
  float px = i.p0.x + sin(TAU * i.p1.z * uGp + i.p1.w) * i.p1.y + sin(TAU * i.p2.y * uGp + i.p2.z) * i.p2.x;
  float py = i.p0.y - u * i.p1.x;
  float d = i.p3.y * (1.0 - 0.3 * u) * 12.0;
  o.pos = a <= 0.003 ? float4(2.0, 2.0, 2.0, 1.0) : ToClip(float2(px, py) + i.corner * d);
  return o;
}
Texture2D tSprite : register(t0);
SamplerState sSprite : register(s0);
float4 PsEmber(EmOut i) : SV_Target {
  float4 c = tSprite.Sample(sSprite, i.uv) * i.a;
  if (c.a <= 0.0) discard;
  return float4(c.rgb + uEmberBias, c.a);
}

float4 VsCal(uint id : SV_VertexID) : SV_Position {
  return float4(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
float4 PsCal() : SV_Target { return float4(uGp, uGp, uGp, uGp); }
)";

struct Params {
    float rect[4], display[4];
    float gp, margin, scale, crackBias;
    float emberBias, pad[3];
};

struct State {
    ComPtr<ID3D11VertexShader> vsBg, vsCrack, vsEmber, vsCal;
    ComPtr<ID3D11PixelShader> psBg, psCrack, psEmber, psCal;
    ComPtr<ID3D11InputLayout> layoutBg, layoutCrack, layoutEmber;
    ComPtr<ID3D11Buffer> quad, crackVerts, crackIndices, emberVerts, params;
    DXGI_FORMAT indexFormat = DXGI_FORMAT_R32_UINT;
    unsigned indexCount = 0, emberCount = 0, emberInstanceOffset = 0;
    ComPtr<ID3D11ShaderResourceView> noise, sprite;
    ComPtr<ID3D11SamplerState> wrap, clamp;
    ComPtr<ID3D11BlendState> opaque, add;
    ComPtr<ID3D11RasterizerState> raster;
} s;

bool Compile(const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(kShaders, std::strlen(kShaders), "backdrop", nullptr, nullptr, entry, target,
        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &errors);
    if (FAILED(hr)) {
        engine::DebugLog("[menubg] %s shader failed: %s\n", entry,
            errors ? static_cast<const char*>(errors->GetBufferPointer()) : "?");
        return false;
    }
    return true;
}

bool Vs(ID3D11Device* dev, const char* entry, ComPtr<ID3D11VertexShader>& vs,
        const D3D11_INPUT_ELEMENT_DESC* layout, UINT n, ComPtr<ID3D11InputLayout>* il) {
    ComPtr<ID3DBlob> b;
    if (!Compile(entry, "vs_4_0", b)) return false;
    if (FAILED(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vs))) return false;
    return !il || SUCCEEDED(dev->CreateInputLayout(layout, n, b->GetBufferPointer(), b->GetBufferSize(), &*il));
}
bool Ps(ID3D11Device* dev, const char* entry, ComPtr<ID3D11PixelShader>& ps) {
    ComPtr<ID3DBlob> b;
    return Compile(entry, "ps_4_0", b) &&
           SUCCEEDED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ps));
}
bool Buffer(ID3D11Device* dev, UINT bind, const void* data, size_t bytes, ComPtr<ID3D11Buffer>& out) {
    D3D11_BUFFER_DESC d{};
    d.ByteWidth = UINT(bytes);
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = bind;
    D3D11_SUBRESOURCE_DATA init{data, 0, 0};
    return SUCCEEDED(dev->CreateBuffer(&d, &init, &out));
}
}

bool Setup(const Data& in) {
    s = State{};
    ID3D11Device* dev = Device();
    if (!dev || !in.crackVerts || !in.indices || !in.embers || !in.noise || !in.sprite) return false;

    const D3D11_INPUT_ELEMENT_DESC bg[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    const D3D11_INPUT_ELEMENT_DESC crack[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R8G8B8A8_SINT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    const D3D11_INPUT_ELEMENT_DESC ember[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
    if (!Vs(dev, "VsBg", s.vsBg, bg, 1, &s.layoutBg) || !Ps(dev, "PsBg", s.psBg) ||
        !Vs(dev, "VsCrack", s.vsCrack, crack, 4, &s.layoutCrack) || !Ps(dev, "PsCrack", s.psCrack) ||
        !Vs(dev, "VsEmber", s.vsEmber, ember, 5, &s.layoutEmber) || !Ps(dev, "PsEmber", s.psEmber) ||
        !Vs(dev, "VsCal", s.vsCal, nullptr, 0, nullptr) || !Ps(dev, "PsCal", s.psCal)) {
        s = State{};
        return false;
    }

    const float quad[12] = {0, 0, 3840, 0, 0, 2160, 3840, 0, 3840, 2160, 0, 2160};
    bool ok = Buffer(dev, D3D11_BIND_VERTEX_BUFFER, quad, sizeof(quad), s.quad) &&
              Buffer(dev, D3D11_BIND_VERTEX_BUFFER, in.crackVerts, size_t(in.crackVertCount) * 32, s.crackVerts);
    // 16-bit indices whenever they fit, as on OpenGL.
    s.indexCount = in.indexCount;
    if (ok && in.crackVertCount <= 65535) {
        std::vector<uint16_t> compact(in.indices, in.indices + in.indexCount);
        s.indexFormat = DXGI_FORMAT_R16_UINT;
        ok = Buffer(dev, D3D11_BIND_INDEX_BUFFER, compact.data(), compact.size() * 2, s.crackIndices);
    } else if (ok) {
        ok = Buffer(dev, D3D11_BIND_INDEX_BUFFER, in.indices, size_t(in.indexCount) * 4, s.crackIndices);
    }
    s.emberCount = in.emberCount;
    s.emberInstanceOffset = 8 * sizeof(float);
    ok = ok && Buffer(dev, D3D11_BIND_VERTEX_BUFFER, in.embers,
                      (8 + size_t(in.emberCount) * 16) * sizeof(float), s.emberVerts);
    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth = sizeof(Params);
    cb.Usage = D3D11_USAGE_DEFAULT;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok = ok && SUCCEEDED(dev->CreateBuffer(&cb, nullptr, &s.params));

    // Noise: one channel, filtered, repeating. Sprite: one level, clamped.
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = 128;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA ni{in.noise, 128, 0};
    ComPtr<ID3D11Texture2D> noise, sprite;
    ok = ok && SUCCEEDED(dev->CreateTexture2D(&td, &ni, &noise)) &&
         SUCCEEDED(dev->CreateShaderResourceView(noise.Get(), nullptr, &s.noise));
    // The sprite is one level, as the OpenGL path's is.
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    D3D11_SUBRESOURCE_DATA si{in.sprite, 128 * 4, 0};
    ok = ok && SUCCEEDED(dev->CreateTexture2D(&td, &si, &sprite)) &&
         SUCCEEDED(dev->CreateShaderResourceView(sprite.Get(), nullptr, &s.sprite));

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ok = ok && SUCCEEDED(dev->CreateSamplerState(&sd, &s.wrap));
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ok = ok && SUCCEEDED(dev->CreateSamplerState(&sd, &s.clamp));

    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bd, &s.opaque));
    auto& rt = bd.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = rt.DestBlend = rt.SrcBlendAlpha = rt.DestBlendAlpha = D3D11_BLEND_ONE;
    rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bd, &s.add));
    // The backdrop covers its whole rectangle: no scissor (as on OpenGL).
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ok = ok && SUCCEEDED(dev->CreateRasterizerState(&rd, &s.raster));
    if (!ok) { s = State{}; return false; }
    return true;
}

int CalibrateLevel() {
    ID3D11Device* dev = Device();
    ID3D11DeviceContext* ctx = Context();
    if (!dev || !s.vsCal) return -1;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = 1;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target, readback;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &target)) ||
        FAILED(dev->CreateRenderTargetView(target.Get(), nullptr, &rtv))) return -1;
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &readback))) return -1;

    ComPtr<ID3D11RenderTargetView> prevRtv;
    ComPtr<ID3D11DepthStencilView> prevDsv;
    ctx->OMGetRenderTargets(1, &prevRtv, &prevDsv);
    UINT nvp = 1;
    D3D11_VIEWPORT prevVp{};
    ctx->RSGetViewports(&nvp, &prevVp);

    Params p{};
    p.gp = 0.6f / 255.0f;
    ctx->UpdateSubresource(s.params.Get(), 0, nullptr, &p, 0, 0);
    const float zero[4] = {0, 0, 0, 0};
    ctx->ClearRenderTargetView(rtv.Get(), zero);
    ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    const D3D11_VIEWPORT vp{0, 0, 1, 1, 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(s.raster.Get());
    ctx->OMSetBlendState(s.add.Get(), nullptr, 0xffffffff);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(s.vsCal.Get(), nullptr, 0);
    ctx->PSSetShader(s.psCal.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, s.params.GetAddressOf());
    ctx->Draw(3, 0);
    ctx->CopyResource(readback.Get(), target.Get());
    int level = -1;
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx->Map(readback.Get(), 0, D3D11_MAP_READ, 0, &m))) {
        level = static_cast<const uint8_t*>(m.pData)[0];
        ctx->Unmap(readback.Get(), 0);
    }
    ctx->OMSetRenderTargets(1, prevRtv.GetAddressOf(), prevDsv.Get());
    if (nvp) ctx->RSSetViewports(1, &prevVp);
    return level;
}

void Render(const Frame& f) {
    ID3D11DeviceContext* ctx = Context();
    if (!ctx || !s.vsBg) return;
    D3D11_VIEWPORT vp{};
    UINT nvp = 1;
    ctx->RSGetViewports(&nvp, &vp);             // ImGui's: the whole framebuffer
    const float fbw = vp.Width, fbh = vp.Height;
    if (!nvp || fbw <= 0 || fbh <= 0 || f.dispW <= 0 || f.dispH <= 0) return;
    const float sx = (f.x1 - f.x0) * (fbw / f.dispW) / 3840.0f;
    const float sy = (f.y1 - f.y0) * (fbh / f.dispH) / 2160.0f;
    const float scale = std::sqrt(sx * sy);
    if (scale <= 0) return;

    Params p{};
    p.rect[0] = f.x0; p.rect[1] = f.y0; p.rect[2] = f.x1; p.rect[3] = f.y1;
    p.display[0] = f.dispW; p.display[1] = f.dispH; p.display[2] = -1.0f; p.display[3] = fbh;
    p.gp = f.gp;
    p.margin = 1.0f / scale;
    p.scale = scale;
    p.crackBias = f.crackBias;
    p.emberBias = f.emberBias;
    ctx->UpdateSubresource(s.params.Get(), 0, nullptr, &p, 0, 0);
    ctx->VSSetConstantBuffers(0, 1, s.params.GetAddressOf());
    ctx->PSSetConstantBuffers(0, 1, s.params.GetAddressOf());
    ctx->RSSetState(s.raster.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // Backdrop: replaces what is under it.
    ctx->OMSetBlendState(s.opaque.Get(), nullptr, 0xffffffff);
    UINT stride = 8, offset = 0;
    ctx->IASetInputLayout(s.layoutBg.Get());
    ctx->IASetVertexBuffers(0, 1, s.quad.GetAddressOf(), &stride, &offset);
    ctx->VSSetShader(s.vsBg.Get(), nullptr, 0);
    ctx->PSSetShader(s.psBg.Get(), nullptr, 0);
    ctx->PSSetShaderResources(0, 1, s.noise.GetAddressOf());
    ctx->PSSetSamplers(0, 1, s.wrap.GetAddressOf());
    ctx->Draw(6, 0);

    // Cracks and embers: added on, premultiplied.
    ctx->OMSetBlendState(s.add.Get(), nullptr, 0xffffffff);
    if (f.cracks) {
        stride = 32;
        ctx->IASetInputLayout(s.layoutCrack.Get());
        ctx->IASetVertexBuffers(0, 1, s.crackVerts.GetAddressOf(), &stride, &offset);
        ctx->IASetIndexBuffer(s.crackIndices.Get(), s.indexFormat, 0);
        ctx->VSSetShader(s.vsCrack.Get(), nullptr, 0);
        ctx->PSSetShader(s.psCrack.Get(), nullptr, 0);
        ctx->DrawIndexedInstanced(s.indexCount, 3, 0, 0, 0);
    }
    if (f.embers) {
        ID3D11Buffer* bufs[2] = {s.emberVerts.Get(), s.emberVerts.Get()};
        const UINT strides[2] = {8, 64}, offsets[2] = {0, s.emberInstanceOffset};
        ctx->IASetInputLayout(s.layoutEmber.Get());
        ctx->IASetVertexBuffers(0, 2, bufs, strides, offsets);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        ctx->VSSetShader(s.vsEmber.Get(), nullptr, 0);
        ctx->PSSetShader(s.psEmber.Get(), nullptr, 0);
        ctx->PSSetShaderResources(0, 1, s.sprite.GetAddressOf());
        ctx->PSSetSamplers(0, 1, s.clamp.GetAddressOf());
        ctx->DrawInstanced(4, s.emberCount, 0, 0);
    }
}

void Shutdown() { s = State{}; }
}

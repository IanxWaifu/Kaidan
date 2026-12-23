// See cutin_d3d11.hpp. Each shader below is the GLSL of the same name in
// ui/cutin_fx.cpp, translated; the comments there explain the arithmetic.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "cutin_d3d11.hpp"
#include "native_gpu.hpp"
#include "duel_engine.hpp"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>

namespace kaidan::gpu::cutin {
namespace {
using Microsoft::WRL::ComPtr;

constexpr int kGradTexels = 8;
constexpr UINT kVtxBytes = 64, kDotBytes = 32, kSegBytes = 48;

const char* kShaders = R"(
cbuffer DrawParams : register(b0) { float2 uSize; float2 uPad0; };
cbuffer CompParams : register(b1) {
  float4 uRect; int2 uOff; int uKey; float uFlipHeight; float4 uWin; float uEdge; float3 uPad1;
};

struct VOut {
  float4 pos : SV_Position;
  float4 col : COLOR0; float4 shape : TEXCOORD0; float4 grad : TEXCOORD1;
  nointerpolation float2 mode : TEXCOORD2;
};
float4 ToClip(float2 p) {
  return float4(p.x / uSize.x * 2.0 - 1.0, 1.0 - p.y / uSize.y * 2.0, 0.0, 1.0);
}

VOut VsMain(float2 aPos : POSITION, float4 aCol : COLOR, float4 aShape : TEXCOORD0,
            float4 aGrad : TEXCOORD1, float2 aMode : TEXCOORD2) {
  VOut o;
  o.pos = ToClip(aPos);
  o.col = aCol; o.shape = aShape; o.grad = aGrad; o.mode = aMode;
  return o;
}

VOut VsDot(float2 aCorner : POSITION, float4 iGeom : TEXCOORD3, float4 iCol : TEXCOORD4) {
  VOut o;
  float r = iGeom.z;
  float2 rel = aCorner * (max(r, 1.0) + 1.5);
  o.pos = ToClip(iGeom.xy + rel);
  o.col = iCol;
  o.shape = float4(rel, r, r);
  o.grad = float4(rel, 0.0, max(iGeom.w, 1e-6));
  o.mode = float2(2.0, iGeom.w > 0.0 ? 2.0 : 0.0);
  return o;
}

VOut VsSeg(float2 aCorner : POSITION, float4 iP : TEXCOORD3, float4 iW : TEXCOORD4, float4 iCol : TEXCOORD5) {
  VOut o;
  float2 p0 = iP.xy, p1 = iP.zw, d = p1 - p0;
  float L = length(d);
  float2 u = L > 1e-6 ? d / L : float2(1.0, 0.0);
  float2 n = float2(-u.y, u.x);
  float hw = iW.x;
  int fl = int(iW.y + 0.5);
  bool rnd = (fl & 4) != 0, fs = (fl & 1) != 0, fe = (fl & 2) != 0;
  bool js = (fl & 8) != 0, je = (fl & 16) != 0;
  float ext = rnd ? hw + 1.0 : 1.0;
  float across = aCorner.y * (hw + 1.0);
  bool st = aCorner.x < 0.0;
  float off = st ? (fs ? -ext : (js ? -across * iW.z : 0.0))
                 : (fe ? ext : (je ? -across * iW.w : 0.0));
  float along = (st ? 0.0 : L) + off;
  float2 p = (st ? p0 : p1) + (u * off + n * across);
  o.pos = ToClip(p);
  o.col = iCol;
  o.shape = float4(across, rnd ? -hw : hw, fs ? -along : -1e4, fe ? along - L : -1e4);
  o.grad = float4(0.0, 0.0, 0.0, 0.0);
  o.mode = float2(1.0, 0.0);
  return o;
}

Texture2DArray tSpr : register(t2);
Texture2D<float4> tGrads : register(t3);
SamplerState sSpr : register(s2);

float4 gradAt(int row, float t) {
  float4 T0 = tGrads.Load(int3(6, row, 0)), T1 = tGrads.Load(int3(7, row, 0));
  float4 c;
  if (t <= T0.x) c = tGrads.Load(int3(0, row, 0));
  else if (t >= T1.y) c = tGrads.Load(int3(5, row, 0));
  else {
    int k = 0;
    float2 bounds = T0.xy;
    if (t >= T0.y) { k = 1; bounds = T0.yz; }
    if (t >= T0.z) { k = 2; bounds = T0.zw; }
    if (t >= T0.w) { k = 3; bounds = float2(T0.w, T1.x); }
    if (t >= T1.x) { k = 4; bounds = T1.xy; }
    float f = (t - bounds.x) / max(bounds.y - bounds.x, 1e-9);
    c = lerp(tGrads.Load(int3(k, row, 0)), tGrads.Load(int3(k + 1, row, 0)), clamp(f, 0.0, 1.0));
  }
  return float4(c.rgb * c.a, c.a);
}

float4 PsMain(VOut i) : SV_Target {
  float cov = 1.0;
  // The any-ellipse edge distance needs screen derivatives: taken here, in
  // uniform control flow, and used only by that shape.
  float eAny = dot(i.shape.xy, i.shape.xy) - 1.0;
  float2 gAny = float2(ddx(eAny), ddy(eAny));
#if defined(CUTIN_DOT)
  const int sh = 2;
#elif defined(CUTIN_SEG)
  const int sh = 1;
#else
  int sh = int(i.mode.x + 0.5);
#endif
  if (sh == 1) {
    float d = i.shape.x, hw = abs(i.shape.y);
    float beyond = max(i.shape.z, i.shape.w);
    bool cap = i.shape.y < 0.0 && beyond > 0.0;      // round cap: a disc about the end point
    float off = cap ? length(float2(d, beyond)) : abs(d);
    float ends = i.shape.y < 0.0 ? 1.0 : clamp(0.5 - i.shape.z, 0.0, 1.0) * clamp(0.5 - i.shape.w, 0.0, 1.0);
    cov = cap ? clamp(hw + 0.5 - off, 0.0, 1.0) : clamp(min(d + hw, 0.5) - max(d - hw, -0.5), 0.0, 1.0);
    // A line several pixels wide (a big screen) is a beam of light, round across:
    // brightest along its middle and gone at its sides, never a flat ribbon.
    float q = off / (hw + 0.5);
    q = max(0.0, 1.0 - q * q);
    cov = lerp(cov, 1.35 * q * sqrt(q), smoothstep(0.9, 2.6, hw)) * ends;
  } else if (sh == 4) {
    cov = clamp(0.5 - eAny / max(length(gAny), 1e-6), 0.0, 1.0);
  } else if (sh == 2) {
    float2 p = i.shape.xy, r = i.shape.zw;
    float m = min(r.x, r.y), f = 1.0;
    if (m < 1.0) { f = r.x * r.y / ((r.x / m) * (r.y / m)); r /= m; }
    float2 q = p / r;
    float e = dot(q, q) - 1.0;
    float2 g = 2.0 * p / (r * r);
    float dist = e / max(length(g), 1e-6);
    cov = clamp(0.5 - dist, 0.0, 1.0) * f;
  } else if (sh == 3) {
    cov = smoothstep(0.0, i.shape.y, i.shape.x) * smoothstep(1.0, 1.0 - i.shape.y, i.shape.x);
  }
  if (cov <= 0.0) discard;
#if defined(CUTIN_SEG)
  return i.col * cov;
#elif defined(CUTIN_DOT)
  float4 c = i.col;
  if (i.mode.y > 0.0)
    c *= 1.0 - clamp(length(i.grad.xy) / max(i.grad.w, 1e-6), 0.0, 1.0);
  return c * cov;
#else
  int pm = int(i.mode.y + 0.5);
  int kind = pm - (pm / 8) * 8;
  int row = pm / 8 - 1;
  float4 c = i.col;
  if (kind == 1 || kind == 2) {
    float t;
    if (kind == 1) t = i.grad.x;
    else t = (length(i.grad.xy) - i.grad.z) / max(i.grad.w - i.grad.z, 1e-6);
    t = clamp(t, 0.0, 1.0);
    c *= (1.0 - t);
  } else if (kind == 5 || kind == 6) {
    float t;
    if (kind == 5) t = i.grad.x;
    else t = (length(i.grad.xy) - i.grad.z) / max(i.grad.w - i.grad.z, 1e-6);
    float4 gradient = gradAt(row, t);
    if (gradient.a == 0.0) discard;
    c *= gradient;
  } else if (kind == 3) {
    // The sprite array has one level, so level 0 is what any sampling reads.
    c *= tSpr.SampleLevel(sSpr, float3(i.grad.xy, i.grad.z), 0.0);
    c = ceil(c * 255.0 - 0.001) / 255.0;
  } else if (kind == 7) {
    float4 T = floor(tSpr.SampleLevel(sSpr, float3(i.grad.xy, i.grad.z), 0.0) * 255.0 + 0.05);
    c = floor(T * (floor(i.col.a * 255.0 + 0.5) + 1.0) / 256.0) / 255.0;
  }
  return c * cov;
#endif
}

float4 VsComp(uint id : SV_VertexID) : SV_Position {
  float2 k = float2((id == 1 || id == 2 || id == 4) ? 1.0 : 0.0,
                    (id == 2 || id == 4 || id == 5) ? 1.0 : 0.0);
  return float4(lerp(uRect.xy, uRect.zw, k), 0.0, 1.0);
}
Texture2D<float4> tTarget : register(t0);
float h(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }
float4 PsComp(float4 pos : SV_Position) : SV_Target {
  // The dither and the border fade are keyed to bottom-up window
  // coordinates, as OpenGL's are; the target itself is stored top row first.
  float2 fc = pos.xy;
  fc.y = uFlipHeight - fc.y;
  float4 c = tTarget.Load(int3(int2(pos.xy) - uOff, 0));
  if (uKey == 1) c.a = max(c.r, max(c.g, c.b));
  float d = min(min(fc.x - uWin.x, uWin.x + uWin.z - fc.x), min(fc.y - uWin.y, uWin.y + uWin.w - fc.y));
  c *= smoothstep(0.0, uEdge, d);
  if (c.a <= 0.0) discard;
  float n = h(fc) + h(fc + float2(17.31, 5.77)) - 1.0;
  c.rgb = max(c.rgb + n / 255.0, 0.0);
  return c;
}
)";

struct DrawParams { float size[2], pad[2]; };
struct CompParams {
    float rect[4]; int off[2]; int key; float flipHeight; float win[4]; float edge; float pad[3];
};

struct Dynamic { ComPtr<ID3D11Buffer> buf; size_t cap = 0; };

struct State {
    ComPtr<ID3D11VertexShader> vsMain, vsDot, vsSeg, vsComp;
    ComPtr<ID3D11PixelShader> psMain, psDot, psSeg, psComp;
    ComPtr<ID3D11InputLayout> layoutMain, layoutDot, layoutSeg;
    ComPtr<ID3D11Buffer> corners, drawParams, compParams;
    Dynamic verts, dots, segs;
    ComPtr<ID3D11ShaderResourceView> spr;
    ComPtr<ID3D11SamplerState> sprSampler;
    ComPtr<ID3D11Texture2D> grads;
    ComPtr<ID3D11ShaderResourceView> gradsView;
    int gradRows = 0;
    std::vector<float> gradsUploaded;
    ComPtr<ID3D11BlendState> over, lighter;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> noDepth;
    ComPtr<ID3D11Texture2D> target;
    ComPtr<ID3D11RenderTargetView> targetRtv;
    ComPtr<ID3D11ShaderResourceView> targetSrv;
    int tw = 0, th = 0;
} s;

bool Compile(const char* entry, const char* target, const char* define, ComPtr<ID3DBlob>& out) {
    const D3D_SHADER_MACRO macros[] = {{define, "1"}, {nullptr, nullptr}};
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(kShaders, std::strlen(kShaders), "cutin", define ? macros : nullptr, nullptr,
        entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &errors);
    if (FAILED(hr)) {
        engine::DebugLog("[cutin] %s%s%s shader failed: %s\n", entry, define ? " " : "", define ? define : "",
            errors ? static_cast<const char*>(errors->GetBufferPointer()) : "?");
        return false;
    }
    return true;
}

bool Vs(ID3D11Device* dev, const char* entry, ComPtr<ID3D11VertexShader>& vs,
        const D3D11_INPUT_ELEMENT_DESC* layout, UINT n, ComPtr<ID3D11InputLayout>* il) {
    ComPtr<ID3DBlob> b;
    if (!Compile(entry, "vs_4_0", nullptr, b)) return false;
    if (FAILED(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vs))) return false;
    return !il || SUCCEEDED(dev->CreateInputLayout(layout, n, b->GetBufferPointer(), b->GetBufferSize(), &*il));
}
bool Ps(ID3D11Device* dev, const char* entry, const char* define, ComPtr<ID3D11PixelShader>& ps) {
    ComPtr<ID3DBlob> b;
    return Compile(entry, "ps_4_0", define, b) &&
           SUCCEEDED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ps));
}

// IEEE half from float, rounding to nearest even (what a driver does when it
// stores float data in a 16-bit float texture).
uint16_t Half(float f) {
    uint32_t x; std::memcpy(&x, &f, 4);
    const uint32_t sign = (x >> 16) & 0x8000u;
    uint32_t mant = x & 0x7FFFFFu;
    int exp = int((x >> 23) & 0xFF);
    if (exp == 0xFF) return uint16_t(sign | 0x7C00u | (mant ? 0x200u : 0u));
    exp = exp - 127 + 15;
    if (exp >= 0x1F) return uint16_t(sign | 0x7C00u);
    if (exp <= 0) {
        if (exp < -10) return uint16_t(sign);
        mant |= 0x800000u;
        const int shift = 14 - exp;
        uint32_t h = mant >> shift;
        const uint32_t rem = mant & ((1u << shift) - 1), half = 1u << (shift - 1);
        if (rem > half || (rem == half && (h & 1u))) ++h;
        return uint16_t(sign | h);
    }
    uint32_t h = (uint32_t(exp) << 10) | (mant >> 13);
    const uint32_t rem = mant & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (h & 1u))) ++h;   // may carry into the exponent: correct
    return uint16_t(sign | h);
}

bool Upload(Dynamic& d, const void* data, size_t bytes) {
    if (!bytes) return true;
    ID3D11Device* dev = Device();
    if (bytes > d.cap) {
        size_t cap = std::max<size_t>(bytes + bytes / 2, 4096);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = UINT(cap);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        d.buf.Reset(); d.cap = 0;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &d.buf))) return false;
        d.cap = cap;
    }
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(Context()->Map(d.buf.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
    std::memcpy(m.pData, data, bytes);
    Context()->Unmap(d.buf.Get(), 0);
    return true;
}

bool EnsureGrads(int rows) {
    if (s.grads && s.gradRows >= rows) return true;
    s.grads.Reset(); s.gradsView.Reset(); s.gradsUploaded.clear(); s.gradRows = 0;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = kGradTexels;
    td.Height = UINT(rows);
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(Device()->CreateTexture2D(&td, nullptr, &s.grads)) ||
        FAILED(Device()->CreateShaderResourceView(s.grads.Get(), nullptr, &s.gradsView))) {
        s.grads.Reset(); s.gradsView.Reset();
        return false;
    }
    s.gradRows = rows;
    return true;
}

// A 16-bit target at least w x h, grown with headroom as on OpenGL.
bool EnsureTarget(int w, int h, int capW, int capH) {
    if (s.target && s.tw >= w && s.th >= h) return true;
    const int nw = std::min(std::max(w, int(w * 1.3f)), std::max(w, capW));
    const int nh = std::min(std::max(h, int(h * 1.3f)), std::max(h, capH));
    FreeTarget();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = UINT(nw);
    td.Height = UINT(nh);
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    ID3D11Device* dev = Device();
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &s.target)) ||
        FAILED(dev->CreateRenderTargetView(s.target.Get(), nullptr, &s.targetRtv)) ||
        FAILED(dev->CreateShaderResourceView(s.target.Get(), nullptr, &s.targetSrv))) {
        engine::DebugLog("[cutin] offscreen target %dx%d failed\n", nw, nh);
        FreeTarget();
        return false;
    }
    s.tw = nw; s.th = nh;
    return true;
}
}

bool Setup(const float* sprites, int layers) {
    s = State{};
    ID3D11Device* dev = Device();
    if (!dev || !sprites || layers <= 0) return false;
    const D3D11_INPUT_ELEMENT_DESC main[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 56, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    const D3D11_INPUT_ELEMENT_DESC dot[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 4, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
    const D3D11_INPUT_ELEMENT_DESC seg[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 4, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 5, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
    if (!Vs(dev, "VsMain", s.vsMain, main, 5, &s.layoutMain) || !Ps(dev, "PsMain", nullptr, s.psMain) ||
        !Vs(dev, "VsDot", s.vsDot, dot, 3, &s.layoutDot) || !Ps(dev, "PsMain", "CUTIN_DOT", s.psDot) ||
        !Vs(dev, "VsSeg", s.vsSeg, seg, 4, &s.layoutSeg) || !Ps(dev, "PsMain", "CUTIN_SEG", s.psSeg) ||
        !Vs(dev, "VsComp", s.vsComp, nullptr, 0, nullptr) || !Ps(dev, "PsComp", nullptr, s.psComp)) {
        s = State{};
        return false;
    }

    bool ok = true;
    {
        const float corners[12] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(corners);
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{corners, 0, 0};
        ok = SUCCEEDED(dev->CreateBuffer(&bd, &init, &s.corners));
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.ByteWidth = sizeof(DrawParams);
        ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &s.drawParams));
        bd.ByteWidth = sizeof(CompParams);
        ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &s.compParams));
    }
    {
        std::vector<uint16_t> half(size_t(64) * 64 * 4 * layers);
        for (size_t i = 0; i < half.size(); ++i) half[i] = Half(sprites[i]);
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = 64;
        td.MipLevels = 1;
        td.ArraySize = UINT(layers);
        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        std::vector<D3D11_SUBRESOURCE_DATA> init(static_cast<size_t>(layers));
        for (int l = 0; l < layers; ++l)
            init[size_t(l)] = {half.data() + size_t(l) * 64 * 64 * 4, 64 * 8, 64 * 64 * 8};
        ComPtr<ID3D11Texture2D> tex;
        ok = ok && SUCCEEDED(dev->CreateTexture2D(&td, init.data(), &tex)) &&
             SUCCEEDED(dev->CreateShaderResourceView(tex.Get(), nullptr, &s.spr));
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        ok = ok && SUCCEEDED(dev->CreateSamplerState(&sd, &s.sprSampler));
    }
    ok = ok && EnsureGrads(64);
    {
        D3D11_BLEND_DESC bd{};
        auto& rt = bd.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlend = rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        ok = ok && SUCCEEDED(dev->CreateBlendState(&bd, &s.over));
        rt.DestBlend = rt.DestBlendAlpha = D3D11_BLEND_ONE;
        ok = ok && SUCCEEDED(dev->CreateBlendState(&bd, &s.lighter));
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        ok = ok && SUCCEEDED(dev->CreateRasterizerState(&rd, &s.raster));
        D3D11_DEPTH_STENCIL_DESC dd{};
        dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        dd.StencilReadMask = dd.StencilWriteMask = 0xFF;
        ok = ok && SUCCEEDED(dev->CreateDepthStencilState(&dd, &s.noDepth));
    }
    // The 16-bit target, proven once, as the OpenGL path does.
    ok = ok && EnsureTarget(8, 8, 8, 8);
    FreeTarget();
    if (!ok) { s = State{}; return false; }
    return true;
}

bool Render(const Streams& in, int w, int h, int capW, int capH) {
    ID3D11DeviceContext* ctx = Context();
    if (!ctx || !s.vsMain || !EnsureTarget(w, h, capW, capH)) return false;
    if (!Upload(s.verts, in.verts, size_t(in.vertCount) * kVtxBytes) ||
        !Upload(s.dots, in.dots, size_t(in.dotCount) * kDotBytes) ||
        !Upload(s.segs, in.segs, size_t(in.segCount) * kSegBytes))
        return false;
    if (in.gradRows > 0) {
        if (in.gradRows > s.gradRows && !EnsureGrads(in.gradRows + in.gradRows / 2)) return false;
        // Only the rows that changed since the last upload, as on OpenGL.
        const size_t rowFloats = size_t(kGradTexels) * 4;
        size_t first = 0, end = size_t(in.gradRows) * rowFloats;
        if (s.gradsUploaded.size() == end) {
            auto same = [&](size_t o) {
                return std::memcmp(s.gradsUploaded.data() + o, in.grads + o, rowFloats * sizeof(float)) == 0;
            };
            while (first < end && same(first)) first += rowFloats;
            while (end > first && same(end - rowFloats)) end -= rowFloats;
        }
        if (first != end) {
            const D3D11_BOX box{0, UINT(first / rowFloats), 0, UINT(kGradTexels), UINT(end / rowFloats), 1};
            ctx->UpdateSubresource(s.grads.Get(), 0, &box, in.grads + first, UINT(rowFloats * sizeof(float)), 0);
            s.gradsUploaded.assign(in.grads, in.grads + size_t(in.gradRows) * rowFloats);
        }
    }

    const DrawParams dp{{float(w), float(h)}, {0, 0}};
    ctx->UpdateSubresource(s.drawParams.Get(), 0, nullptr, &dp, 0, 0);
    ComPtr<ID3D11RenderTargetView> prevRtv;
    ComPtr<ID3D11DepthStencilView> prevDsv;
    ctx->OMGetRenderTargets(1, &prevRtv, &prevDsv);
    const float zero[4] = {0, 0, 0, 0};
    ctx->ClearRenderTargetView(s.targetRtv.Get(), zero);
    ctx->OMSetRenderTargets(1, s.targetRtv.GetAddressOf(), nullptr);
    const D3D11_VIEWPORT vp{0, 0, float(w), float(h), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(s.raster.Get());
    ctx->OMSetDepthStencilState(s.noDepth.Get(), 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetConstantBuffers(0, 1, s.drawParams.GetAddressOf());
    ID3D11ShaderResourceView* views[2] = {s.spr.Get(), s.gradsView.Get()};
    ctx->PSSetShaderResources(2, 2, views);
    ctx->PSSetSamplers(2, 1, s.sprSampler.GetAddressOf());
    ctx->GSSetShader(nullptr, nullptr, 0);

    int cur = -1, lastBlend = -1;
    for (int k = 0; k < in.batchCount; ++k) {
        const Batch& b = in.batches[k];
        if (b.count <= 0) continue;
        if (b.type != cur) {
            cur = b.type;
            if (cur == 0) {
                const UINT stride = kVtxBytes, offset = 0;
                ctx->IASetInputLayout(s.layoutMain.Get());
                ctx->IASetVertexBuffers(0, 1, s.verts.buf.GetAddressOf(), &stride, &offset);
                ctx->VSSetShader(s.vsMain.Get(), nullptr, 0);
                ctx->PSSetShader(s.psMain.Get(), nullptr, 0);
            } else {
                const bool dots = cur == 1;
                ID3D11Buffer* bufs[2] = {s.corners.Get(), dots ? s.dots.buf.Get() : s.segs.buf.Get()};
                const UINT strides[2] = {8, dots ? kDotBytes : kSegBytes}, offsets[2] = {0, 0};
                ctx->IASetInputLayout(dots ? s.layoutDot.Get() : s.layoutSeg.Get());
                ctx->IASetVertexBuffers(0, 2, bufs, strides, offsets);
                ctx->VSSetShader(dots ? s.vsDot.Get() : s.vsSeg.Get(), nullptr, 0);
                ctx->PSSetShader(dots ? s.psDot.Get() : s.psSeg.Get(), nullptr, 0);
            }
        }
        if (lastBlend != b.blend) {
            ctx->OMSetBlendState(b.blend == 1 ? s.lighter.Get() : s.over.Get(), nullptr, 0xFFFFFFFF);
            lastBlend = b.blend;
        }
        if (b.type == 0) ctx->Draw(UINT(b.count), UINT(b.first));
        else ctx->DrawInstanced(6, UINT(b.count), 0, UINT(b.first));
    }
    ctx->OMSetRenderTargets(1, prevRtv.GetAddressOf(), prevDsv.Get());
    return true;
}

void Draw(const Composite& c) {
    ID3D11DeviceContext* ctx = Context();
    if (!ctx || !s.targetSrv) return;
    CompParams cp{};
    cp.rect[0] = float(c.rx0 / double(c.fbw) * 2 - 1);
    cp.rect[1] = float(1 - c.ry1 / double(c.fbh) * 2);
    cp.rect[2] = float(c.rx1 / double(c.fbw) * 2 - 1);
    cp.rect[3] = float(1 - c.ry0 / double(c.fbh) * 2);
    cp.off[0] = c.rx0; cp.off[1] = c.ry0;
    cp.key = c.keyed ? 1 : 0;
    cp.flipHeight = float(c.fbh);
    cp.win[0] = c.winX; cp.win[1] = c.winY; cp.win[2] = c.winW; cp.win[3] = c.winH;
    cp.edge = c.edge;
    ctx->UpdateSubresource(s.compParams.Get(), 0, nullptr, &cp, 0, 0);
    const D3D11_VIEWPORT vp{0, 0, float(c.fbw), float(c.fbh), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(s.raster.Get());
    ctx->OMSetDepthStencilState(s.noDepth.Get(), 0);
    ctx->OMSetBlendState(s.over.Get(), nullptr, 0xFFFFFFFF);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(s.vsComp.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(1, 1, s.compParams.GetAddressOf());
    ctx->PSSetShader(s.psComp.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(1, 1, s.compParams.GetAddressOf());
    ctx->PSSetShaderResources(0, 1, s.targetSrv.GetAddressOf());
    ctx->Draw(6, 0);
    // The target is a render target again next frame: leave no view of it bound.
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
}

bool ReadBack(int w, int h, std::vector<uint16_t>& rgba) {
    ID3D11DeviceContext* ctx = Context();
    if (!ctx || !s.target || w <= 0 || h <= 0 || w > s.tw || h > s.th) return false;
    D3D11_TEXTURE2D_DESC td{};
    s.target->GetDesc(&td);
    td.Width = UINT(w); td.Height = UINT(h);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(Device()->CreateTexture2D(&td, nullptr, &staging))) return false;
    const D3D11_BOX box{0, 0, 0, UINT(w), UINT(h), 1};
    ctx->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, s.target.Get(), 0, &box);
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    rgba.resize(size_t(w) * h * 4);
    for (int y = 0; y < h; ++y)
        std::memcpy(rgba.data() + size_t(y) * w * 4, static_cast<const uint8_t*>(m.pData) + size_t(y) * m.RowPitch,
                    size_t(w) * 8);
    ctx->Unmap(staging.Get(), 0);
    return true;
}

bool HasTarget() { return s.target != nullptr; }

void FreeTarget() {
    s.targetSrv.Reset(); s.targetRtv.Reset(); s.target.Reset();
    s.tw = s.th = 0;
}

void Shutdown() { s = State{}; }
}

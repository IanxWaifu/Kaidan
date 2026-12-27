// The single cards' cut-ins on native Direct3D 11. See signature_d3d11.hpp.
#include "signature_d3d11.hpp"
#include "native_gpu.hpp"
#include <d3d11.h>
#include <wrl/client.h>

namespace kaidan::gpu::signature {
using Microsoft::WRL::ComPtr;

namespace {
#include "shaders/aeternum_dxbc.inc"

struct State {
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> numbers;
    ComPtr<ID3D11SamplerState> smp;
    ComPtr<ID3D11BlendState> over;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> noDepth;
} s;
}

bool Setup() {
    s = State{};
    ID3D11Device* dev = Device();
    if (!dev) return false;
    bool ok = SUCCEEDED(dev->CreateVertexShader(kVsAeternum, sizeof(kVsAeternum), nullptr, &s.vs)) &&
              SUCCEEDED(dev->CreatePixelShader(kPsAeternum, sizeof(kPsAeternum), nullptr, &s.ps));
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(float) * 4 * kNumbers;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &s.numbers));
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
    ok = ok && SUCCEEDED(dev->CreateSamplerState(&sd, &s.smp));
    D3D11_BLEND_DESC bl{};
    auto& rt = bl.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = rt.SrcBlendAlpha = D3D11_BLEND_ONE;
    rt.DestBlend = rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bl, &s.over));
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ok = ok && SUCCEEDED(dev->CreateRasterizerState(&rd, &s.raster));
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    ok = ok && SUCCEEDED(dev->CreateDepthStencilState(&dd, &s.noDepth));
    if (!ok) s = State{};
    return ok;
}

void Draw(const float (&v)[kNumbers][4], ImTextureID picture, int fbw, int fbh) {
    ID3D11DeviceContext* ctx = Context();
    auto* view = reinterpret_cast<ID3D11ShaderResourceView*>(static_cast<intptr_t>(picture));
    if (!ctx || !s.ps || !view) return;
    ctx->UpdateSubresource(s.numbers.Get(), 0, nullptr, v, 0, 0);
    const D3D11_VIEWPORT vp{0, 0, float(fbw), float(fbh), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(s.raster.Get());
    ctx->OMSetDepthStencilState(s.noDepth.Get(), 0);
    ctx->OMSetBlendState(s.over.Get(), nullptr, 0xFFFFFFFF);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->VSSetShader(s.vs.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, s.numbers.GetAddressOf());
    ctx->PSSetShader(s.ps.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, s.numbers.GetAddressOf());
    ctx->PSSetShaderResources(0, 1, &view);
    ctx->PSSetSamplers(0, 1, s.smp.GetAddressOf());
    ctx->Draw(6, 0);
}

void Shutdown() { s = State{}; }
}

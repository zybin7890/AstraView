// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
// clang-format off
#include "hdrdisplay.h"
#include <QColorSpace>
#include <QVector>
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstring>
// clang-format on

namespace view::hdr
{
namespace
{
using Microsoft::WRL::ComPtr;
constexpr auto scRgb = DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
constexpr auto fp16  = DXGI_FORMAT_R16G16B16A16_FLOAT;

// scRGB uses a fixed 80 cd/m² unit. The user's SDR content brightness on an
// HDR desktop can differ, so obtain the white level for this specific output.
float sdrWhiteFor ( const WCHAR* device )
{
    UINT32 pathCount = 0, modeCount = 0;
    if ( GetDisplayConfigBufferSizes ( QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount ) != ERROR_SUCCESS )
        return 0;
    QVector<DISPLAYCONFIG_PATH_INFO> paths ( pathCount );
    QVector<DISPLAYCONFIG_MODE_INFO> modes ( modeCount );
    if ( QueryDisplayConfig ( QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data (), &modeCount, modes.data (), nullptr )
         != ERROR_SUCCESS )
        return 0;
    for ( UINT32 i = 0; i < pathCount; ++i )
    {
        const auto&                      path = paths.at ( i );
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header = {
            DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,
            sizeof ( source ),
            path.sourceInfo.adapterId,
            path.sourceInfo.id
        };
        if ( DisplayConfigGetDeviceInfo ( &source.header ) != ERROR_SUCCESS
             || lstrcmpiW ( source.viewGdiDeviceName, device ) != 0 )
            continue;
        DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
        white.header = {
            DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL,
            sizeof ( white ),
            path.targetInfo.adapterId,
            path.targetInfo.id
        };
        if ( DisplayConfigGetDeviceInfo ( &white.header ) == ERROR_SUCCESS )
            return white.SDRWhiteLevel * .08f;
    }
    return 0;
}

Display outputFor ( HWND window, ComPtr<IDXGIAdapter1>* selected = nullptr )
{
    Display    result;
    const auto monitor = MonitorFromWindow ( window, MONITOR_DEFAULTTONEAREST );
    result.monitor     = reinterpret_cast<quintptr> ( monitor );
    ComPtr<IDXGIFactory1> factory;
    if ( FAILED ( CreateDXGIFactory1 ( IID_PPV_ARGS ( &factory ) ) ) )
        return result;
    for ( UINT a = 0;; ++a )
    {
        ComPtr<IDXGIAdapter1> adapter;
        if ( FAILED ( factory->EnumAdapters1 ( a, &adapter ) ) )
            break;
        for ( UINT o = 0;; ++o )
        {
            ComPtr<IDXGIOutput> output;
            if ( FAILED ( adapter->EnumOutputs ( o, &output ) ) )
                break;
            ComPtr<IDXGIOutput6> advanced;
            DXGI_OUTPUT_DESC1    desc{};
            if ( FAILED ( output.As ( &advanced ) ) || FAILED ( advanced->GetDesc1 ( &desc ) )
                 || desc.Monitor != monitor )
                continue;
            result.known     = true;
            result.active    = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            result.bits      = int ( desc.BitsPerColor );
            result.peak      = desc.MaxLuminance;
            result.fullFrame = desc.MaxFullFrameLuminance;
            if ( result.active && !selected )
                result.sdrWhite = sdrWhiteFor ( desc.DeviceName );
            if ( selected )
                *selected = adapter;
            return result;
        }
    }
    return result;
}
} // namespace

Display displayFor ( WId id )
{
    return outputFor ( reinterpret_cast<HWND> ( id ) );
}

struct Presenter::Device
{
    HWND                        window{};
    QSize                       size;
    ComPtr<ID3D11Device>        gpu;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain3>     swap;

    HRESULT init ( HWND hwnd, QSize frameSize )
    {
        window = hwnd;
        size   = frameSize;
        ComPtr<IDXGIAdapter1> adapter;
        outputFor ( hwnd, &adapter );
        auto hr = D3D11CreateDevice (
            adapter.Get (),
            adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,
            0,
            D3D11_SDK_VERSION,
            &gpu,
            nullptr,
            &context
        );
        if ( FAILED ( hr ) )
            return hr;
        ComPtr<IDXGIDevice>   dxgi;
        ComPtr<IDXGIAdapter>  owner;
        ComPtr<IDXGIFactory2> factory;
        if ( FAILED ( hr = gpu.As ( &dxgi ) ) || FAILED ( hr = dxgi->GetAdapter ( &owner ) )
             || FAILED ( hr = owner->GetParent ( IID_PPV_ARGS ( &factory ) ) ) )
            return hr;

        // Static images retain their aspect in the host widget. DXGI scales the
        // linear-light surface to the client rectangle without an SDR paint pass.
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width            = UINT ( size.width () );
        desc.Height           = UINT ( size.height () );
        desc.Format           = fp16;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount      = 2;
        desc.Scaling          = DXGI_SCALING_STRETCH;
        desc.AlphaMode        = DXGI_ALPHA_MODE_IGNORE;
        desc.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        ComPtr<IDXGISwapChain1> chain;
        if ( FAILED ( hr = factory->CreateSwapChainForHwnd ( gpu.Get (), hwnd, &desc, nullptr, nullptr, &chain ) )
             || FAILED ( hr = chain.As ( &swap ) ) )
            return hr;
        factory->MakeWindowAssociation ( hwnd, DXGI_MWA_NO_ALT_ENTER );
        UINT support = 0;
        if ( FAILED ( hr = swap->CheckColorSpaceSupport ( scRgb, &support ) ) )
            return hr;
        if ( !( support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT ) )
            return DXGI_ERROR_UNSUPPORTED;
        return swap->SetColorSpace1 ( scRgb );
    }

    // Optional verification of the unmodified FP16 buffer, before Present discards it.
    HRESULT capture ( ID3D11Texture2D* frame, QImage& result )
    {
        D3D11_TEXTURE2D_DESC desc{};
        frame->GetDesc ( &desc );
        desc.BindFlags      = 0;
        desc.MiscFlags      = 0;
        desc.Usage          = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> copy;
        auto                    hr = gpu->CreateTexture2D ( &desc, nullptr, &copy );
        if ( FAILED ( hr ) )
            return hr;
        result = QImage ( size, QImage::Format_RGBA16FPx4 );
        if ( result.isNull () )
            return E_OUTOFMEMORY;
        result.setColorSpace ( QColorSpace::SRgbLinear );
        context->CopyResource ( copy.Get (), frame );
        D3D11_MAPPED_SUBRESOURCE rows{};
        if ( FAILED ( hr = context->Map ( copy.Get (), 0, D3D11_MAP_READ, 0, &rows ) ) )
            return hr;
        for ( int y = 0; y < size.height (); ++y )
            std::memcpy (
                result.scanLine ( y ),
                static_cast<const uchar*> ( rows.pData ) + size_t ( y ) * rows.RowPitch,
                size_t ( size.width () ) * 8
            );
        context->Unmap ( copy.Get (), 0 );
        return S_OK;
    }
    HRESULT upload ( const QImage& frame, QImage* readback )
    {
        ComPtr<ID3D11Texture2D> buffer;
        auto                    hr = swap->GetBuffer ( 0, IID_PPV_ARGS ( &buffer ) );
        if ( FAILED ( hr ) )
            return hr;
        context->UpdateSubresource ( buffer.Get (), 0, nullptr, frame.constBits (), UINT ( frame.bytesPerLine () ), 0 );
        if ( readback && FAILED ( hr = capture ( buffer.Get (), *readback ) ) )
            return hr;
        return swap->Present ( 1, 0 );
    }
};
Presenter::Presenter ()  = default;
Presenter::~Presenter () = default;
void Presenter::reset ()
{
    device.reset ();
}
bool Presenter::present ( WId id, const QImage& frame, QString& error, QImage* readback )
{
    error.clear ();
    if ( !id || frame.isNull () || frame.format () != QImage::Format_RGBA16FPx4 )
    {
        error = "无法创建 HDR 画面。";
        return false;
    }
    auto    hwnd = reinterpret_cast<HWND> ( id );
    HRESULT hr   = S_OK;
    if ( !device || device->window != hwnd || device->size != frame.size () )
    {
        device = std::make_unique<Device> ();
        hr     = device->init ( hwnd, frame.size () );
    }
    if ( SUCCEEDED ( hr ) )
        hr = device->upload ( frame, readback );
    if ( SUCCEEDED ( hr ) )
        return true;
    reset ();
    error = QString ( "scRGB 输出不可用（0x%1）。" ).arg ( quint32 ( hr ), 8, 16, QChar ( '0' ) );
    return false;
}
} // namespace view::hdr

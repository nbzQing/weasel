#define NOMINMAX
#include "NativeCandidateAcrylic.h"

#include <DispatcherQueue.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <roapi.h>
#include <windows.ui.composition.interop.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.Desktop.h>
#include <winrt/Windows.UI.Composition.h>

#include "WeaselGaussianBlurEffect.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "runtimeobject.lib")

namespace weasel {

namespace comp = winrt::Windows::UI::Composition;
namespace comp_abi = ABI::Windows::UI::Composition;
namespace composition_pixel = winrt::Windows::Graphics::DirectX;

struct NativeCandidateAcrylic::Resources {
  bool roInitialized = false;
  winrt::Windows::System::DispatcherQueueController queue{nullptr};
  comp::Desktop::DesktopWindowTarget target{nullptr};
  comp::Compositor compositor{nullptr};
  comp::ContainerVisual root{nullptr};
  comp::SpriteVisual material{nullptr};
  comp::SpriteVisual foreground{nullptr};
  comp::CompositionRoundedRectangleGeometry clipGeometry{nullptr};
  comp::CompositionDrawingSurface surface{nullptr};
  winrt::com_ptr<ID2D1Device> device;
  winrt::com_ptr<ID2D1Bitmap> bitmap;
  SIZE size{1, 1};
  float blurAmount = -1.0f;
  comp::CompositionBackdropBrush backdrop{nullptr};

  ~Resources() {
    target = nullptr;
    foreground = nullptr;
    material = nullptr;
    root = nullptr;
    clipGeometry = nullptr;
    surface = nullptr;
    backdrop = nullptr;
    compositor = nullptr;
    bitmap = nullptr;
    device = nullptr;
    if (queue) {
      try {
        queue.ShutdownQueueAsync();
      } catch (...) {
      }
      queue = nullptr;
    }
    if (roInitialized)
      RoUninitialize();
  }

  void Prepare(float blur) {
    winrt::check_hresult(RoInitialize(RO_INIT_SINGLETHREADED));
    roInitialized = true;
    if (!winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) {
      // Older systems use the layered candidate bitmap.
      const HMODULE core = LoadLibraryExW(L"CoreMessaging.dll", nullptr,
                                          LOAD_LIBRARY_SEARCH_SYSTEM32);
      if (!core)
        winrt::throw_last_error();
      const auto create =
          reinterpret_cast<decltype(&CreateDispatcherQueueController)>(
              GetProcAddress(core, "CreateDispatcherQueueController"));
      DispatcherQueueOptions options{sizeof(options), DQTYPE_THREAD_CURRENT,
                                     DQTAT_COM_STA};
      const HRESULT hr =
          create
              ? create(options,
                       reinterpret_cast<
                           ABI::Windows::System::IDispatcherQueueController**>(
                           winrt::put_abi(queue)))
              : E_NOTIMPL;
      FreeLibrary(core);
      winrt::check_hresult(hr);
    }

    compositor = comp::Compositor();
    root = compositor.CreateContainerVisual();
    root.RelativeSizeAdjustment({1.0f, 1.0f});
    backdrop = compositor.CreateHostBackdropBrush();
    material = compositor.CreateSpriteVisual();
    material.IsVisible(false);
    SetBlur(blur);
    clipGeometry = compositor.CreateRoundedRectangleGeometry();
    material.Clip(compositor.CreateGeometricClip(clipGeometry));
    root.Children().InsertAtBottom(material);

    winrt::com_ptr<ID3D11Device> gpu;
    HRESULT hr =
        D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                          D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                          D3D11_SDK_VERSION, gpu.put(), nullptr, nullptr);
    if (FAILED(hr)) {
      winrt::check_hresult(
          D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                            D3D11_SDK_VERSION, gpu.put(), nullptr, nullptr));
    }
    winrt::check_hresult(
        D2D1CreateDevice(gpu.as<IDXGIDevice>().get(), nullptr, device.put()));
    comp::CompositionGraphicsDevice graphics{nullptr};
    winrt::check_hresult(
        compositor.as<comp_abi::ICompositorInterop>()->CreateGraphicsDevice(
            device.get(),
            reinterpret_cast<comp_abi::ICompositionGraphicsDevice**>(
                winrt::put_abi(graphics))));
    surface = graphics.CreateDrawingSurface(
        {1.0f, 1.0f},
        composition_pixel::DirectXPixelFormat::B8G8R8A8UIntNormalized,
        composition_pixel::DirectXAlphaMode::Premultiplied);
    foreground = compositor.CreateSpriteVisual();
    foreground.Brush(compositor.CreateSurfaceBrush(surface));
    foreground.IsVisible(false);
    root.Children().InsertAtTop(foreground);
  }
  void SetBlur(float blur) {
    if (blurAmount == blur)
      return;
    auto effect = winrt::make_self<weasel_acrylic::GaussianBlurEffect>();
    effect->Source = comp::CompositionEffectSourceParameter(L"source");
    effect->BlurAmount = blur;
    effect->BorderMode = D2D1_BORDER_MODE_HARD;
    const auto brush =
        compositor
            .CreateEffectFactory(
                effect.as<winrt::Windows::Graphics::Effects::IGraphicsEffect>())
            .CreateBrush();
    brush.SetSourceParameter(L"source", backdrop);
    material.Brush(brush);
    blurAmount = blur;
  }
};

NativeCandidateAcrylic::NativeCandidateAcrylic(
    std::unique_ptr<Resources> resources)
    : resources_(std::move(resources)) {}
NativeCandidateAcrylic::~NativeCandidateAcrylic() = default;

std::unique_ptr<NativeCandidateAcrylic> NativeCandidateAcrylic::Prepare(
    float blur) noexcept {
  try {
    auto resources = std::make_unique<Resources>();
    resources->Prepare(blur);
    return std::unique_ptr<NativeCandidateAcrylic>(
        new NativeCandidateAcrylic(std::move(resources)));
  } catch (...) {
    return {};
  }
}

bool NativeCandidateAcrylic::Attach(HWND hwnd, float blur) noexcept {
  try {
    BOOL enabled = TRUE;
    // Host backdrop brush attribute (available on Windows 11).
    winrt::check_hresult(
        DwmSetWindowAttribute(hwnd, 17, &enabled, sizeof(enabled)));
    auto& r = *resources_;
    r.SetBlur(blur);
    const auto interop =
        r.compositor.as<comp_abi::Desktop::ICompositorDesktopInterop>();
    winrt::check_hresult(interop->CreateDesktopWindowTarget(
        hwnd, true,
        reinterpret_cast<comp_abi::Desktop::IDesktopWindowTarget**>(
            winrt::put_abi(r.target))));
    r.target.Root(r.root);
    return true;
  } catch (...) {
    Detach();
    return false;
  }
}

void NativeCandidateAcrylic::UpdateBlur(float blur) noexcept {
  try {
    resources_->SetBlur(blur);
  } catch (...) {
    // Keep the last usable material if the compositor rejects an update.
  }
}

void NativeCandidateAcrylic::Detach() noexcept {
  auto& r = *resources_;
  try {
    if (r.target)
      r.target.Root(nullptr);
    r.foreground.IsVisible(false);
    r.material.IsVisible(false);
  } catch (...) {
  }
  r.target = nullptr;
}

bool NativeCandidateAcrylic::Present(const void* pixels,
                                     int width,
                                     int height,
                                     const RECT& content,
                                     int radius) noexcept {
  if (!pixels || width <= 0 || height <= 0)
    return false;
  try {
    auto& r = *resources_;
    if (!r.target)
      return false;
    auto draw = r.surface.as<comp_abi::ICompositionDrawingSurfaceInterop>();
    if (r.size.cx != width || r.size.cy != height) {
      winrt::check_hresult(draw->Resize({width, height}));
      r.size = {width, height};
      r.bitmap = nullptr;
      r.foreground.Size({float(width), float(height)});
    }
    winrt::com_ptr<ID2D1DeviceContext> dc;
    POINT offset{};
    winrt::check_hresult(draw->BeginDraw(nullptr, __uuidof(ID2D1DeviceContext),
                                         dc.put_void(), &offset));
    D2D1_BITMAP_PROPERTIES format{};
    format.dpiX = format.dpiY = 96.0f;
    format.pixelFormat = {DXGI_FORMAT_B8G8R8A8_UNORM,
                          D2D1_ALPHA_MODE_PREMULTIPLIED};
    const HRESULT uploaded =
        r.bitmap ? r.bitmap->CopyFromMemory(nullptr, pixels, UINT(width) * 4)
                 : dc->CreateBitmap({UINT(width), UINT(height)}, pixels,
                                    UINT(width) * 4, format, r.bitmap.put());
    if (SUCCEEDED(uploaded)) {
      dc->SetDpi(96.0f, 96.0f);
      dc->Clear(D2D1::ColorF(0, 0, 0, 0));
      dc->DrawBitmap(
          r.bitmap.get(),
          D2D1::RectF(float(offset.x), float(offset.y), float(offset.x + width),
                      float(offset.y + height)));
    }
    const HRESULT finished = draw->EndDraw();
    winrt::check_hresult(uploaded);
    winrt::check_hresult(finished);

    const float contentWidth = float(content.right - content.left);
    const float contentHeight = float(content.bottom - content.top);
    r.material.IsVisible(contentWidth > 0 && contentHeight > 0);
    if (contentWidth > 0 && contentHeight > 0) {
      r.material.Offset({float(content.left), float(content.top), 0.0f});
      r.material.Size({contentWidth, contentHeight});
      r.clipGeometry.Size({contentWidth, contentHeight});
      r.clipGeometry.CornerRadius({float(radius), float(radius)});
    }
    r.foreground.IsVisible(true);
    return true;
  } catch (...) {
    return false;
  }
}

}  // namespace weasel

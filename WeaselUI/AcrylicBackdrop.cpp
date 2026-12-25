#define NOMINMAX
#include "AcrylicBackdrop.h"

#include <DispatcherQueue.h>
#include <dwmapi.h>
#include <roapi.h>
#include <windows.ui.composition.interop.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.Desktop.h>
#include <winrt/Windows.UI.Composition.h>
#include <algorithm>

#include "WeaselGaussianBlurEffect.h"

#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "dxguid.lib")

namespace weasel {
namespace comp = winrt::Windows::UI::Composition;
namespace desktop = ABI::Windows::UI::Composition::Desktop;

namespace {
DWORD Preference(const wchar_t* name, DWORD fallback) {
  DWORD value = 0;
  DWORD bytes = sizeof(value);
  const auto result = RegGetValueW(
      HKEY_CURRENT_USER, L"Software\\Rime\\Weasel\\UserSettings", name,
      RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &value, &bytes);
  return result == ERROR_SUCCESS ? value : fallback;
}
}  // namespace

struct AcrylicBackdrop::Resources {
  bool initialized = false;
  winrt::Windows::System::DispatcherQueueController queue{nullptr};
  comp::Compositor compositor{nullptr};
  comp::Desktop::DesktopWindowTarget target{nullptr};
  comp::SpriteVisual material{nullptr};
  comp::CompositionRoundedRectangleGeometry clip{nullptr};
  RECT bounds{};
  int radius = 0;
  DWORD tint = 82;
  DWORD lastSettings = MAXDWORD;

  ~Resources() {
    target = nullptr;
    material = nullptr;
    clip = nullptr;
    compositor = nullptr;
    if (queue) {
      try {
        queue.ShutdownQueueAsync();
      } catch (...) {
      }
      queue = nullptr;
    }
    if (initialized)
      RoUninitialize();
  }

  void Prepare() {
    winrt::check_hresult(RoInitialize(RO_INIT_SINGLETHREADED));
    initialized = true;
    if (!winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) {
      HMODULE core = LoadLibraryExW(L"CoreMessaging.dll", nullptr,
                                    LOAD_LIBRARY_SEARCH_SYSTEM32);
      if (!core)
        winrt::throw_last_error();
      const auto create =
          reinterpret_cast<decltype(&CreateDispatcherQueueController)>(
              GetProcAddress(core, "CreateDispatcherQueueController"));
      DispatcherQueueOptions options{sizeof(options), DQTYPE_THREAD_CURRENT,
                                     DQTAT_COM_STA};
      HRESULT hr =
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
    material = compositor.CreateSpriteVisual();
    material.IsVisible(false);
    clip = compositor.CreateRoundedRectangleGeometry();
    material.Clip(compositor.CreateGeometricClip(clip));
  }

  void ConfigureMaterial() {
    // Compatible with the saved blur and tint percentages of the 0.17.4 fork.
    const DWORD settings = Preference(L"AcrylicMaterial", 60 | (82 << 8));
    if (settings == lastSettings)
      return;
    const DWORD blur = std::min<DWORD>(settings & 0xff, 100);
    tint = std::min<DWORD>(settings >> 8, 100);

    auto effect = winrt::make_self<weasel_acrylic::GaussianBlurEffect>();
    effect->Source = comp::CompositionEffectSourceParameter(L"source");
    effect->BlurAmount = 0.5f + 47.5f * (blur / 100.0f);
    auto brush =
        compositor
            .CreateEffectFactory(
                effect.as<winrt::Windows::Graphics::Effects::IGraphicsEffect>())
            .CreateBrush();
    brush.SetSourceParameter(L"source", compositor.CreateHostBackdropBrush());
    material.Brush(brush);
    lastSettings = settings;
  }
};

AcrylicBackdrop::AcrylicBackdrop() = default;
AcrylicBackdrop::~AcrylicBackdrop() = default;

void AcrylicBackdrop::Attach(HWND window) noexcept {
  BOOL enabled = TRUE;
  if (Preference(L"AcrylicEnabled", 1) != 1 ||
      FAILED(DwmSetWindowAttribute(window, DWMWA_USE_HOSTBACKDROPBRUSH,
                                   &enabled, sizeof(enabled))))
    return;
  try {
    if (!resources_) {
      resources_ = std::make_unique<Resources>();
      resources_->Prepare();
    }
    auto& r = *resources_;
    r.ConfigureMaterial();
    auto interop = r.compositor.as<desktop::ICompositorDesktopInterop>();
    // FALSE selects the underlay. Upstream owns the TRUE layer.
    winrt::check_hresult(interop->CreateDesktopWindowTarget(
        window, FALSE,
        reinterpret_cast<desktop::IDesktopWindowTarget**>(
            winrt::put_abi(r.target))));
    r.target.Root(r.material);
  } catch (...) {
    resources_.reset();
  }
}

void AcrylicBackdrop::Detach() noexcept {
  if (!resources_ || !resources_->target)
    return;
  try {
    resources_->target.Root(nullptr);
    resources_->material.IsVisible(false);
    resources_->bounds = {};
    resources_->target = nullptr;
  } catch (...) {
    resources_.reset();
  }
}

uint32_t AcrylicBackdrop::Update(const RECT* content,
                                 int radius,
                                 uint32_t color) noexcept {
  if (!resources_ || !resources_->target)
    return color;
  auto& r = *resources_;
  try {
    if (!content || IsRectEmpty(content) || !(color >> 24)) {
      if (!IsRectEmpty(&r.bounds)) {
        r.material.IsVisible(false);
        r.bounds = {};
      }
      return color;
    }
    if (!EqualRect(content, &r.bounds) || radius != r.radius) {
      const float width = float(content->right - content->left);
      const float height = float(content->bottom - content->top);
      const float corner =
          std::clamp(float(radius), 0.0f, std::min(width, height) * 0.5f);
      r.material.Offset({float(content->left), float(content->top), 0.0f});
      r.material.Size({width, height});
      r.clip.Size({width, height});
      r.clip.CornerRadius({corner, corner});
      r.material.IsVisible(true);
      r.bounds = *content;
      r.radius = radius;
    }
    const uint32_t alpha = ((color >> 24) * r.tint + 50) / 100;
    return (color & 0x00ffffffu) | (alpha << 24);
  } catch (...) {
    resources_.reset();
    return color;
  }
}

}  // namespace weasel

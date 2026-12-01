// Host and window operations are controlled here. The TSF coordinate reader
// and candidate/IPC forwarding are extracted from the production code.
#include "../../include/CandidateFirstPosition.h"

namespace composition_placement {

static const HWND kDocument = reinterpret_cast<HWND>(1);
static const HWND kDocumentCaret = reinterpret_cast<HWND>(2);
static const HWND kOtherCaret = reinterpret_cast<HWND>(3);
static RECT documentWindow{100, 200, 700, 680};
static HWND caretWindow = kDocumentCaret;
static int dpiMultiplier = 1;
static BOOL FixtureWindowRect(HWND, RECT* rc) {
  *rc = documentWindow;
  return TRUE;
}
static BOOL FixturePhysicalPoint(HWND, POINT* point) {
  point->x *= dpiMultiplier;
  point->y *= dpiMultiplier;
  return TRUE;
}
static BOOL FixtureIsChild(HWND parent, HWND child) {
  return parent == kDocument && child == kDocumentCaret;
}
static DWORD FixtureWindowThread(HWND, LPDWORD) {
  return 42;
}
static BOOL FixtureGuiThread(DWORD thread, GUITHREADINFO* info) {
  if (thread != 42)
    return FALSE;
  info->hwndFocus = kDocumentCaret;
  info->hwndCaret = caretWindow;
  info->rcCaret = {20, 30, 22, 56};
  return TRUE;
}
static BOOL FixtureClientToScreen(HWND, POINT* point) {
  point->x += documentWindow.left;
  point->y += documentWindow.top;
  return TRUE;
}

constexpr DWORD TF_ES_READ = 2;
constexpr DWORD TF_DEFAULT_SELECTION = 0;
constexpr int IID_ITfInsertAtSelection = 1;
constexpr int TF_ANCHOR_START = 0;

struct ITfInsertAtSelection : RefCounted {};
struct Range : RefCounted {
  bool atStart = false;
  HRESULT Collapse(TfEditCookie, int anchor) {
    atStart = anchor == TF_ANCHOR_START;
    return S_OK;
  }
};
using ITfRange = Range;

struct TF_SELECTION {
  Range* range;
};
struct ITfContextView : RefCounted {
  RECT extent = {};
  HRESULT result = S_OK;
  RECT documentExtent = {};
  HRESULT GetScreenExt(RECT* screen) {
    *screen = documentExtent;
    return S_OK;
  }
  HRESULT GetWnd(HWND* window) {
    *window = kDocument;
    return S_OK;
  }
  Range* readRange = nullptr;
  HRESULT GetTextExt(TfEditCookie, Range* range, RECT* rect, BOOL* clipped) {
    *rect = extent;
    *clipped = FALSE;
    readRange = range;
    return result;
  }
};
struct ITfComposition : RefCounted {
  com_ptr<Range> range = new Range;
  HRESULT GetRange(Range** result) {
    *result = range;
    (*result)->AddRef();
    return S_OK;
  }
};

class CEditSession;
struct ITfContext : RefCounted {
  com_ptr<Range> selectionRange = new Range;
  com_ptr<ITfContextView> view = new ITfContextView;
  DWORD requestFlags = 0;
  HRESULT QueryInterface(int, void** object) {
    auto* insertAtSelection = new ITfInsertAtSelection;
    insertAtSelection->AddRef();
    *object = insertAtSelection;
    return S_OK;
  }
  HRESULT GetSelection(TfEditCookie,
                       DWORD,
                       ULONG,
                       TF_SELECTION* selection,
                       ULONG* count) {
    *count = selectionRange ? 1 : 0;
    selection->range = selectionRange;
    if (selection->range)
      selection->range->AddRef();
    return S_OK;
  }
  HRESULT GetActiveView(ITfContextView** result) {
    *result = view;
    (*result)->AddRef();
    return S_OK;
  }
  HRESULT RequestEditSession(DWORD,
                             CEditSession* session,
                             DWORD flags,
                             HRESULT* result);
};

struct PositionSink {
  RECT last = {};
  int updates = 0;
  bool fromComposition = false;
  bool firstFrameConflict = false;
  void UpdateInputPosition(const RECT& rc,
                           bool currentComposition = false,
                           bool conflict = false) {
    firstFrameConflict = conflict;
    last = rc;
    fromComposition = currentComposition;
    ++updates;
  }
};
struct Candidate : PositionSink, RefCounted {
  struct {
    bool enhanced_position = false;
  } settings;
  bool needsPosition = false;
  auto& style() { return settings; }
  bool NeedsCompositionPosition() const { return needsPosition; }
};
struct WeaselTSF : RefCounted {
  com_ptr<ITfComposition> _pComposition;
  com_ptr<ITfContextView> _compositionStartView;
  RECT _compositionStartExtent{};
  com_ptr<Candidate> _cand = new Candidate;
  const DWORD _tfClientId = 1;
  BOOL _fCUASWorkaroundTested = FALSE;
  PositionSink m_client;
  bool _IsCurrentComposition(ITfComposition* rc) { return _pComposition == rc; }
  bool _IsComposing() { return _pComposition != nullptr; }
  BOOL _UpdateCompositionWindow(com_ptr<ITfContext> context);
  void _SetCompositionPosition(const RECT& rc,
                               bool fromComposition,
                               bool firstFrameConflict);
  bool _NeedsCompositionPosition() const;
};
class CEditSession : public RefCounted {
 public:
  CEditSession(com_ptr<WeaselTSF> service, com_ptr<ITfContext> context)
      : _pTextService(service), _pContext(context) {
    refs = 1;
  }
  virtual HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie) = 0;

 protected:
  com_ptr<WeaselTSF> _pTextService;
  com_ptr<ITfContext> _pContext;
};

HRESULT ITfContext::RequestEditSession(DWORD,
                                       CEditSession* session,
                                       DWORD flags,
                                       HRESULT* result) {
  requestFlags = flags;
  *result = session->DoEditSession(1);
  return S_OK;
}

#define GetWindowRect composition_placement::FixtureWindowRect
#define LogicalToPhysicalPointForPerMonitorDPI \
  composition_placement::FixturePhysicalPoint
#define IsChild composition_placement::FixtureIsChild
#define GetWindowThreadProcessId composition_placement::FixtureWindowThread
#define GetGUIThreadInfo composition_placement::FixtureGuiThread
#define ClientToScreen composition_placement::FixtureClientToScreen
#include "obj/placement-under-test.inc"
#undef GetWindowRect
#undef LogicalToPhysicalPointForPerMonitorDPI
#undef IsChild
#undef GetWindowThreadProcessId
#undef GetGUIThreadInfo
#undef ClientToScreen

void Run() {
  com_ptr<WeaselTSF> service = new WeaselTSF;
  com_ptr<ITfContext> context = new ITfContext;
  service->_pComposition = new ITfComposition;

  auto checkPosition = [&](const RECT& expected, int updates) {
    Check(service->m_client.updates == updates &&
              service->_cand->updates == updates &&
              EqualRect(&service->m_client.last, &expected) &&
              EqualRect(&service->_cand->last, &expected),
          "the TSF rectangle did not reach both native placement consumers");
  };

  context->view->extent = {-1234, 310, -1210, 336};
  Check(service->_UpdateCompositionWindow(context) &&
            context->requestFlags == (TF_ES_READ | TF_ES_ASYNCDONTCARE) &&
            context->view->readRange == service->_pComposition->range &&
            service->_pComposition->range->atStart,
        "placement must read the composition start in a native read session");
  checkPosition(context->view->extent, 1);
  Check(service->_cand->fromComposition,
        "a current composition extent must be tagged for first show");

  service->_cand->style().enhanced_position = true;
  service->_UpdateCompositionWindow(context);
  checkPosition({120, 230, 122, 256}, 2);
  context->view->extent = {435, 430, 465, 456};
  service->_UpdateCompositionWindow(context);
  checkPosition(context->view->extent, 3);

  com_ptr<CGetTextExtentEditSession> stale;
  stale.Attach(new CGetTextExtentEditSession(service, context, context->view,
                                             service->_pComposition, false));
  service->_pComposition.Release();
  stale->DoEditSession(1);
  checkPosition(context->view->extent, 3);
  service->_UpdateCompositionWindow(context);
  Check(context->view->readRange == context->selectionRange,
        "placement after composition ends must use the selection");
  checkPosition(context->view->extent, 4);
  Check(!service->_cand->fromComposition,
        "an idle selection position must not unlock a new composition");

  context->view->extent = {0, 0, 0, 0};
  service->_UpdateCompositionWindow(context);
  checkPosition({435, 430, 465, 456}, 4);

  service->_fCUASWorkaroundTested = FALSE;
  context->view->extent = {435, 430, 435, 430};
  service->_UpdateCompositionWindow(context);
  Check(service->_fCUASWorkaroundTested,
        "the CUAS first-rectangle check must still run");
  checkPosition({435, 430, 465, 456}, 4);
  service->_UpdateCompositionWindow(context);
  checkPosition(context->view->extent, 5);

  service->_pComposition = new ITfComposition;
  service->_cand->needsPosition = true;
  documentWindow = {989, 320, 3837, 1982};
  context->view->documentExtent = {989, 541, 3837, 1982};
  context->view->extent = {1560, 472, 3759, 521};
  service->_UpdateCompositionWindow(context);
  Check(service->m_client.updates == 5 && service->_cand->updates == 5,
        "the recorded worksheet extent must wait for the layout");
  context->view->documentExtent = {950, 744, 1053, 773};
  context->view->extent = {1601, 1240, 1756, 1290};
  service->_UpdateCompositionWindow(context);
  checkPosition(context->view->extent, 6);

  // A viewport scaled on a monitor left of and above the desktop origin.
  // Its physical bounds bring the initial extent within the document.
  dpiMultiplier = 2;
  documentWindow = {-800, -700, 0, 0};
  context->view->documentExtent = {-400, -350, 0, 0};
  context->view->extent = {-380, -500, -320, -460};
  service->_UpdateCompositionWindow(context);
  checkPosition(context->view->extent, 7);

  // The document HWND appears elsewhere in the caller's logical units;
  // those bounds must not redirect a valid extent in physical units.
  documentWindow = {700, 440, 1100, 760};
  context->view->documentExtent = {950, 744, 1053, 773};
  context->view->extent = {1601, 1240, 1756, 1290};
  service->_UpdateCompositionWindow(context);
  checkPosition(context->view->extent, 8);

  dpiMultiplier = 1;
  documentWindow = {100, 200, 700, 680};
  service->_cand->needsPosition = false;
  caretWindow = kOtherCaret;
  service->_UpdateCompositionWindow(context);
  checkPosition(context->view->extent, 9);
  caretWindow = kDocumentCaret;

  // Replay the chat trace case where the obsolete extent repeats and the
  // before-edit caret is one pixel off the final composition extent.
  service->_cand->style().enhanced_position = false;
  context->view->documentExtent = {};
  service->_cand->needsPosition = true;
  service->_compositionStartView = context->view;
  service->_compositionStartExtent = {1914, 1631, 1914, 1659};
  weasel::CandidateFirstPosition first;
  auto offer = [&](const RECT& extent) {
    context->view->extent = extent;
    service->_UpdateCompositionWindow(context);
    first.Update(service->_cand->last, service->_cand->firstFrameConflict);
  };

  offer({1892, 1631, 1892, 1659});
  Check(first.rect && first.waitingForLayout,
        "a conflicting first-frame position must wait for the host layout");
  offer({1892, 1631, 1892, 1659});
  Check(first.waitingForLayout,
        "the same obsolete position must not authorize the first frame");
  offer({1913, 1631, 1913, 1659});
  Check(first.rect && !first.waitingForLayout && first.rect->left == 1913,
        "the first frame must use the new native extent");

  first = {};
  service->_compositionStartExtent = {1913, 1631, 1913, 1659};
  offer({1913, 1631, 1913, 1659});
  Check(first.rect && !first.waitingForLayout,
        "matching caret and composition positions must show immediately");

  first = {};
  offer({1913, 1590, 1913, 1618});
  Check(first.rect && !first.waitingForLayout,
        "a new line must retain native placement and avoidance");

  first = {};
  service->_compositionStartView = new ITfContextView;
  offer({1892, 1631, 1892, 1659});
  Check(first.rect && !first.waitingForLayout,
        "a snapshot from another view must not defer the first frame");

  std::cout << "PASS: conflicting first position waits for the corrected "
               "native extent\n";
  std::cout << "PASS: recorded pre-layout extent held, layout-ready extent "
               "forwarded, "
               "mixed-DPI and unrelated caret protected\n";
  std::cout << "PASS: native TSF read, exact coordinate forwarding, "
               "enhanced placement and CUAS handling\n";
}

}  // namespace composition_placement

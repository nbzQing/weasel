#include "stdafx.h"
#include "WeaselTSF.h"
#include "EditSession.h"
#include "ResponseParser.h"
#include "CandidateList.h"
#include <CandidateFirstPosition.h>

/* Start Composition */
class CStartCompositionEditSession : public CEditSession {
 public:
  CStartCompositionEditSession(com_ptr<WeaselTSF> pTextService,
                               com_ptr<ITfContext> pContext,
                               bool inlinePreeditEnabled)
      : CEditSession(pTextService, pContext),
        _inlinePreeditEnabled(inlinePreeditEnabled) {}

  /* ITfEditSession */
  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  bool _inlinePreeditEnabled;
};

STDMETHODIMP CStartCompositionEditSession::DoEditSession(TfEditCookie ec) {
  HRESULT hr = E_FAIL;
  com_ptr<ITfInsertAtSelection> pInsertAtSelection;
  com_ptr<ITfRange> pRangeComposition;
  if (_pContext->QueryInterface(IID_ITfInsertAtSelection,
                                (LPVOID*)&pInsertAtSelection) != S_OK)
    return hr;
  if (pInsertAtSelection->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, NULL, 0,
                                                &pRangeComposition) != S_OK)
    return hr;

  com_ptr<ITfContextComposition> pContextComposition;
  com_ptr<ITfComposition> pComposition;
  if (_pContext->QueryInterface(IID_ITfContextComposition,
                                (LPVOID*)&pContextComposition) != S_OK)
    return hr;
  // Read the actual insertion point before the host edits its layout.
  com_ptr<ITfContextView> startView;
  RECT startExtent{};
  BOOL empty = FALSE;
  BOOL clipped = FALSE;
  if (!_inlinePreeditEnabled || !pRangeComposition ||
      pRangeComposition->IsEmpty(ec, &empty) != S_OK || !empty ||
      _pContext->GetActiveView(&startView) != S_OK || !startView ||
      startView->GetTextExt(ec, pRangeComposition, &startExtent, &clipped) !=
          S_OK ||
      clipped || !weasel::IsCaretExtent(startExtent)) {
    startView.Release();
  }

  if ((pContextComposition->StartComposition(
           ec, pRangeComposition, _pTextService, &pComposition) == S_OK) &&
      (pComposition != NULL)) {
    _pTextService->_SetComposition(pComposition);
    _pTextService->_compositionStartView = startView;
    _pTextService->_compositionStartExtent = startExtent;
    // CUAS needs a non-empty range to return the initial text extent.
    if (!_inlinePreeditEnabled)
      pRangeComposition->SetText(ec, TF_ST_CORRECTION, L" ", 1);

    /* set selection */
    TF_SELECTION tfSelection;
    pRangeComposition->Collapse(
        ec, _inlinePreeditEnabled ? TF_ANCHOR_END : TF_ANCHOR_START);
    tfSelection.range = pRangeComposition;
    tfSelection.style.ase = TF_AE_NONE;
    tfSelection.style.fInterimChar = FALSE;
    _pContext->SetSelection(ec, 1, &tfSelection);
  }

  return hr;
}

void WeaselTSF::_StartComposition(com_ptr<ITfContext> pContext) {
  com_ptr<CStartCompositionEditSession> pStartCompositionEditSession;
  pStartCompositionEditSession.Attach(new CStartCompositionEditSession(
      this, pContext, _cand->style().inline_preedit));
  _cand->StartUI();
  if (pStartCompositionEditSession != nullptr) {
    HRESULT hr;
    pContext->RequestEditSession(_tfClientId, pStartCompositionEditSession,
                                 TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
  }
}

/* End Composition */
class CEndCompositionEditSession : public CEditSession {
 public:
  CEndCompositionEditSession(com_ptr<WeaselTSF> pTextService,
                             com_ptr<ITfContext> pContext,
                             com_ptr<ITfComposition> pComposition,
                             BOOL clear = TRUE)
      : CEditSession(pTextService, pContext), _clear(clear) {
    _pComposition = pComposition;
  }

  /* ITfEditSession */
  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  com_ptr<ITfComposition> _pComposition;
  BOOL _clear;
};

STDMETHODIMP CEndCompositionEditSession::DoEditSession(TfEditCookie ec) {
  /* Clear the dummy text we set before, if any. */
  if (_pComposition == nullptr)
    return S_OK;
  // Avoid null pointer dereference
  if (!_pTextService || !_pContext)
    return S_OK;

  com_ptr<ITfRange> pCompositionRange;
  // This session owns the composition being ended. The service may already
  // have no current composition, or may be composing new text by now.
  if (_pComposition->GetRange(&pCompositionRange) == S_OK &&
      pCompositionRange != nullptr) {
    _pTextService->_ClearCompositionDisplayAttributes(ec, _pContext,
                                                      pCompositionRange);
    if (_clear)
      pCompositionRange->SetText(ec, 0, L"", 0);
  }

  // Drop ownership before EndComposition(). Some applications notify
  // OnCompositionTerminated synchronously while the old composition ends.
  // Keeping it as the current composition makes that normal notification
  // look like an external abort and can clear a new Rime composition during
  // auto-commit.
  if (_pTextService && _pTextService->_IsCurrentComposition(_pComposition))
    _pTextService->_FinalizeComposition();
  _pComposition->EndComposition(ec);
  return S_OK;
}

void WeaselTSF::_EndComposition(com_ptr<ITfContext> pContext,
                                BOOL clear,
                                BOOL endUI) {
  CEndCompositionEditSession* pEditSession;
  HRESULT hr = E_FAIL;
  com_ptr<ITfComposition> pComposition = _pComposition;

  if (endUI)
    _cand->EndUI();
  if (!pContext || !pComposition)
    return;
  if ((pEditSession = new CEndCompositionEditSession(
           this, pContext, pComposition, clear)) != NULL) {
    const HRESULT requestHr = pContext->RequestEditSession(
        _tfClientId, pEditSession, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
    // Once TSF accepts cleanup, stop blocking fresh input on the old object.
    // A synchronous session already finalized it; a deferred session owns
    // its own object and cleans only the captured range, even if a newer
    // composition has since started. A rejected request retains ownership.
    if (SUCCEEDED(requestHr) && SUCCEEDED(hr) &&
        _IsCurrentComposition(pComposition))
      _FinalizeComposition();
    pEditSession->Release();
  }
}

/* Get Text Extent */
namespace {
bool StartsInBounds(const RECT& bounds, const RECT& extent) {
  return extent.left >= bounds.left && extent.left <= bounds.right &&
         extent.top >= bounds.top && extent.top <= bounds.bottom;
}

bool ToPhysicalBounds(HWND window, const RECT& bounds, RECT& physical) {
  POINT start{bounds.left, bounds.top};
  POINT end{bounds.right, bounds.bottom};
  if (!::LogicalToPhysicalPointForPerMonitorDPI(window, &start) ||
      !::LogicalToPhysicalPointForPerMonitorDPI(window, &end))
    return false;
  physical = {start.x, start.y, end.x, end.y};
  return true;
}

bool IsAboveDocument(const RECT& document, const RECT& extent) {
  return !::IsRectEmpty(&document) && extent.bottom < document.top &&
         extent.right >= document.left && extent.left <= document.right;
}

bool IsPreLayoutExtent(ITfContextView* view, HWND window, const RECT& extent) {
  RECT document{};
  if (view->GetScreenExt(&document) != S_OK ||
      !IsAboveDocument(document, extent))
    return false;
  // Some TSF hosts report the display bounds in window-logical units.
  // Only discard an extent when mapping the bounds cannot put it in the view.
  RECT physical{};
  return !window || !ToPhysicalBounds(window, document, physical) ||
         IsAboveDocument(physical, extent);
}

bool IsInDocumentWindow(HWND document, HWND window) {
  return window && (document == window || ::IsChild(document, window));
}

void UseDocumentCaretIfOutsideView(HWND document, RECT& extent) {
  RECT bounds{};
  if (!document || !::GetWindowRect(document, &bounds) ||
      StartsInBounds(bounds, extent))
    return;
  RECT physical{};
  if (ToPhysicalBounds(document, bounds, physical) &&
      StartsInBounds(physical, extent))
    return;

  const DWORD thread = ::GetWindowThreadProcessId(document, nullptr);
  GUITHREADINFO info{sizeof(info)};
  if (!thread || !::GetGUIThreadInfo(thread, &info) ||
      !IsInDocumentWindow(document, info.hwndFocus) ||
      !IsInDocumentWindow(document, info.hwndCaret) ||
      info.rcCaret.top >= info.rcCaret.bottom)
    return;

  POINT start{info.rcCaret.left, info.rcCaret.top};
  POINT end{info.rcCaret.right, info.rcCaret.bottom};
  if (!::ClientToScreen(info.hwndCaret, &start) ||
      !::ClientToScreen(info.hwndCaret, &end))
    return;
  const RECT caret{start.x, start.y, end.x, end.y};
  if (StartsInBounds(bounds, caret))
    extent = caret;
}
}  // namespace

class CGetTextExtentEditSession : public CEditSession {
 public:
  CGetTextExtentEditSession(com_ptr<WeaselTSF> pTextService,
                            com_ptr<ITfContext> pContext,
                            com_ptr<ITfContextView> pContextView,
                            com_ptr<ITfComposition> pComposition,
                            bool enhancedPosition)
      : CEditSession(pTextService, pContext),
        _pContextView(pContextView),
        _pComposition(pComposition),
        _enhancedPosition(enhancedPosition) {}

  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  com_ptr<ITfContextView> _pContextView;
  com_ptr<ITfComposition> _pComposition;
  bool _enhancedPosition;
};

STDMETHODIMP CGetTextExtentEditSession::DoEditSession(TfEditCookie ec) {
  // A read queued for a closed composition cannot position its replacement.
  if ((_pComposition && !_pTextService->_IsCurrentComposition(_pComposition)) ||
      (!_pComposition && _pTextService->_IsComposing()))
    return S_OK;

  com_ptr<ITfInsertAtSelection> insertAtSelection;
  if (FAILED(_pContext->QueryInterface(IID_ITfInsertAtSelection,
                                       (void**)&insertAtSelection)))
    return E_FAIL;

  TF_SELECTION selection = {};
  ULONG count = 0;
  const HRESULT hr =
      _pContext->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &count);
  com_ptr<ITfRange> selectionRange;
  selectionRange.Attach(selection.range);
  if (FAILED(hr))
    return E_FAIL;

  com_ptr<ITfRange> compositionRange;
  ITfRange* range = selectionRange;
  bool atCompositionStart = false;
  if (_pComposition && _pComposition->GetRange(&compositionRange) == S_OK &&
      compositionRange) {
    atCompositionStart =
        compositionRange->Collapse(ec, TF_ANCHOR_START) == S_OK;
    range = compositionRange;
  }
  if (!range)
    return S_OK;

  RECT rc = {};
  BOOL clipped = FALSE;
  if (_pContextView->GetTextExt(ec, range, &rc, &clipped) != S_OK ||
      (rc.left == 0 && rc.top == 0))
    return S_OK;

  const RECT rawPosition = rc;
  const bool needsFirstPosition =
      _pComposition && _pTextService->_NeedsCompositionPosition();
  if (needsFirstPosition || _enhancedPosition) {
    HWND document = nullptr;
    if (_pContextView->GetWnd(&document) != S_OK)
      document = nullptr;
    // Wait for a later TSF layout read if the provisional text extent is
    // above the document (for example, a worksheet still entering edit mode).
    if (needsFirstPosition && IsPreLayoutExtent(_pContextView, document, rc))
      return S_OK;
    if (_enhancedPosition)
      UseDocumentCaretIfOutsideView(document, rc);
  }

  if ((_pComposition && !_pTextService->_IsCurrentComposition(_pComposition)) ||
      (!_pComposition && _pTextService->_IsComposing()))
    return S_OK;
  const bool firstFrameConflict =
      needsFirstPosition && atCompositionStart && !clipped &&
      EqualRect(&rawPosition, &rc) &&
      _pTextService->_compositionStartView == _pContextView &&
      weasel::HasHorizontalCaretConflict(_pTextService->_compositionStartExtent,
                                         rc);
  _pTextService->_SetCompositionPosition(rc, _pComposition != nullptr,
                                         firstFrameConflict);
  return S_OK;
}

/* Composition Window Handling */
BOOL WeaselTSF::_UpdateCompositionWindow(com_ptr<ITfContext> pContext) {
  com_ptr<ITfContextView> view;
  if (!pContext || pContext->GetActiveView(&view) != S_OK || !view)
    return FALSE;
  com_ptr<CGetTextExtentEditSession> pEditSession;
  pEditSession.Attach(new CGetTextExtentEditSession(
      this, pContext, view, _pComposition, _cand->style().enhanced_position));
  HRESULT hr = E_FAIL;
  pContext->RequestEditSession(_tfClientId, pEditSession,
                               TF_ES_ASYNCDONTCARE | TF_ES_READ, &hr);
  return SUCCEEDED(hr);
}

bool WeaselTSF::_NeedsCompositionPosition() const {
  return _cand->NeedsCompositionPosition();
}

void WeaselTSF::_SetCompositionPosition(const RECT& rc,
                                        bool fromComposition,
                                        bool firstFrameConflict) {
  // Preserve the native CUAS workaround on the first point-like rectangle.
  if (!_fCUASWorkaroundTested) {
    _fCUASWorkaroundTested = TRUE;
    if (rc.top == rc.bottom)
      return;
  }
  m_client.UpdateInputPosition(rc);
  _cand->UpdateInputPosition(rc, fromComposition, firstFrameConflict);
}

/* Inline Preedit */
class CInlinePreeditEditSession : public CEditSession {
 public:
  CInlinePreeditEditSession(com_ptr<WeaselTSF> pTextService,
                            com_ptr<ITfContext> pContext,
                            com_ptr<ITfComposition> pComposition,
                            const std::shared_ptr<weasel::Context> context)
      : CEditSession(pTextService, pContext),
        _pComposition(pComposition),
        _context(context) {}

  /* ITfEditSession */
  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  com_ptr<ITfComposition> _pComposition;
  const std::shared_ptr<weasel::Context> _context;
};

STDMETHODIMP CInlinePreeditEditSession::DoEditSession(TfEditCookie ec) {
  std::wstring preedit = _context->preedit.str;

  com_ptr<ITfRange> pRangeComposition;
  if (_pComposition == nullptr)
    return E_FAIL;
  if ((_pComposition->GetRange(&pRangeComposition)) != S_OK)
    return E_FAIL;

  if ((pRangeComposition->SetText(ec, 0, preedit.c_str(),
                                  static_cast<LONG>(preedit.length()))) != S_OK)
    return E_FAIL;

  /* TODO: Check the availability and correctness of these values */
  int sel_cursor = -1;
  for (size_t i = 0; i < _context->preedit.attributes.size(); i++) {
    if (_context->preedit.attributes.at(i).type == weasel::HIGHLIGHTED) {
      sel_cursor = _context->preedit.attributes.at(i).range.cursor;
      break;
    }
  }

  _pTextService->_SetCompositionDisplayAttributes(ec, _pContext,
                                                  pRangeComposition);

  /* Set caret */
  LONG cch;
  TF_SELECTION tfSelection;
  if (sel_cursor < 0) {
    pRangeComposition->Collapse(ec, TF_ANCHOR_END);
  } else {
    pRangeComposition->Collapse(ec, TF_ANCHOR_START);
    pRangeComposition->ShiftStart(ec, sel_cursor, &cch, NULL);
  }
  tfSelection.range = pRangeComposition;
  tfSelection.style.ase = TF_AE_NONE;
  tfSelection.style.fInterimChar = FALSE;
  _pContext->SetSelection(ec, 1, &tfSelection);

  return S_OK;
}

BOOL WeaselTSF::_ShowInlinePreedit(
    com_ptr<ITfContext> pContext,
    const std::shared_ptr<weasel::Context> context) {
  com_ptr<CInlinePreeditEditSession> pEditSession;
  pEditSession.Attach(
      new CInlinePreeditEditSession(this, pContext, _pComposition, context));
  if (pEditSession != NULL) {
    HRESULT hr;
    pContext->RequestEditSession(_tfClientId, pEditSession,
                                 TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
  }
  return TRUE;
}

/* Update Composition */
class CInsertTextEditSession : public CEditSession {
 public:
  CInsertTextEditSession(com_ptr<WeaselTSF> pTextService,
                         com_ptr<ITfContext> pContext,
                         com_ptr<ITfComposition> pComposition,
                         const std::wstring& text)
      : CEditSession(pTextService, pContext),
        _text(text),
        _pComposition(pComposition) {}

  /* ITfEditSession */
  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  std::wstring _text;
  com_ptr<ITfComposition> _pComposition;
};

STDMETHODIMP CInsertTextEditSession::DoEditSession(TfEditCookie ec) {
  com_ptr<ITfRange> pRange;
  TF_SELECTION tfSelection;
  HRESULT hRet = S_OK;

  if (_pComposition == nullptr)
    return E_FAIL;
  if (FAILED(_pComposition->GetRange(&pRange)))
    return E_FAIL;

  if (FAILED(pRange->SetText(ec, 0, _text.c_str(),
                             static_cast<LONG>(_text.length()))))
    return E_FAIL;

  /* update the selection to an insertion point just past the inserted text. */
  pRange->Collapse(ec, TF_ANCHOR_END);

  tfSelection.range = pRange;
  tfSelection.style.ase = TF_AE_NONE;
  tfSelection.style.fInterimChar = FALSE;

  _pContext->SetSelection(ec, 1, &tfSelection);

  return hRet;
}

BOOL WeaselTSF::_InsertText(com_ptr<ITfContext> pContext,
                            const std::wstring& text) {
  CInsertTextEditSession* pEditSession;
  HRESULT hr;

  if ((pEditSession = new CInsertTextEditSession(this, pContext, _pComposition,
                                                 text)) != NULL) {
    pContext->RequestEditSession(_tfClientId, pEditSession,
                                 TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
    pEditSession->Release();
  }

  return TRUE;
}

void WeaselTSF::_UpdateComposition(com_ptr<ITfContext> pContext) {
  HRESULT hr;

  _pEditSessionContext = pContext;

  _pEditSessionContext->RequestEditSession(
      _tfClientId, this, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
  _async_edit = !!(hr == TF_S_ASYNC);
  _UpdateCompositionWindow(pContext);
}

/* Composition State */
STDMETHODIMP WeaselTSF::OnCompositionTerminated(TfEditCookie ecWrite,
                                                ITfComposition* pComposition) {
  // NOTE:
  // This will be called when an edit session ended up with an empty composition
  // string, Even if it is closed normally. Silly M$.

  // EndComposition() may generate this callback for the composition we just
  // closed. Only an active, matching composition is an external termination.
  if (!_IsCurrentComposition(pComposition))
    return S_OK;

  // A host may terminate the empty TSF composition used for a non-inline
  // preedit. Keep Rime's composing state; the next key will create a fresh
  // TSF composition. Only an inactive Rime session should be aborted here.
  if (_status.composing) {
    _FinalizeComposition();
    return S_OK;
  }

  _AbortComposition();
  return S_OK;
}

void WeaselTSF::_AbortComposition(bool clear) {
  m_client.ClearComposition();
  if (_IsComposing()) {
    _EndComposition(_pEditSessionContext, clear);
  }
  _committed = TRUE;
  _cand->Destroy();
}

void WeaselTSF::_FinalizeComposition() {
  _compositionStartView.Release();
  _pComposition = nullptr;
}

void WeaselTSF::_SetComposition(com_ptr<ITfComposition> pComposition) {
  _compositionStartView.Release();
  _pComposition = pComposition;
}

BOOL WeaselTSF::_IsComposing() {
  return _pComposition != NULL;
}

BOOL WeaselTSF::_IsCurrentComposition(ITfComposition* pComposition) {
  return _pComposition != nullptr && _pComposition == pComposition;
}

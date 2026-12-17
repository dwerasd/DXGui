// DxgMemobox.cpp
// WU 15 0차 계약 자리표시 구현 - 그리기만 하고 입력은 받지 않는다. 작업자 W1 이 설계지시서 6-2 대로 완성한다.
#include "DxgMemobox.h"
#include "DxgKeys.h"


namespace dxgui
{
	C_DXG_MEMOBOX::C_DXG_MEMOBOX()
		: m_pText(nullptr)
		, m_uMax(2000)
		, m_hFont(INVALID_FONT)
		, m_TextColor(Theme().textMain)
		, m_BgColor(Theme().card)
		, m_BorderColor(0xFF8896A8u)
		, m_BorderFocusColor(Theme().accent)
		, m_HintColor(0xFF9AA5B1u)
		, m_bFocused(false)
		, m_uCaret(0)
		, m_uSelAnchor(0)
		, m_bDragSel(false)
		, m_nBlinkCnt(0)
		, m_fScrollY(0.0f)
		, m_fPrefX(-1.0f)
		, m_bCaretToView(false)
		, m_fLayoutW(-1.0f)
		, m_hLayoutFont(INVALID_FONT)
		, m_fLayoutScale(0.0f)
		, m_fLineH(0.0f)
	{
	}

	void C_DXG_MEMOBOX::BindText(std::wstring* _pText, size_t _uMaxUnits)
	{
		m_pText = _pText;
		m_uMax = _uMaxUnits;
		m_uCaret = (_pText != nullptr) ? _pText->size() : 0;
		m_uSelAnchor = m_uCaret;
	}

	bool C_DXG_MEMOBOX::CanScroll() const
	{
		return false;
	}

	void C_DXG_MEMOBOX::SetFocused(bool _b)
	{
		m_bFocused = _b;
		const size_t uLen_ = (m_pText != nullptr) ? m_pText->size() : 0;
		m_uCaret = uLen_;
		m_uSelAnchor = uLen_;
	}

	void C_DXG_MEMOBOX::Render(IDrawContext& _ctx, _DXG_POINT _origin)
	{
		if (!m_bVisible) { return; }
		const _DXG_RECT rc_(_origin.x + m_Rect.x, _origin.y + m_Rect.y, m_Rect.w, m_Rect.h);
		_ctx.FillRect(rc_, m_BgColor);
		_ctx.DrawRectOutline(rc_, m_bFocused ? m_BorderFocusColor : m_BorderColor, 1.0f);
		if (m_pText == nullptr) { return; }
		const float fLineH_ = _ctx.GetFontHeight(m_hFont, m_fFontScale);
		_ctx.PushClipRect(rc_);
		float fY_ = rc_.y + 4.0f;
		size_t uBeg_ = 0;
		while (uBeg_ <= m_pText->size() && fY_ < rc_.y + rc_.h)
		{
			size_t uEnd_ = m_pText->find(L'\n', uBeg_);
			if (uEnd_ == std::wstring::npos) { uEnd_ = m_pText->size(); }
			const std::wstring sLine_ = m_pText->substr(uBeg_, uEnd_ - uBeg_);
			_ctx.DrawText(m_hFont, _DXG_POINT(rc_.x + 4.0f, fY_), sLine_.c_str(), m_TextColor, m_fFontScale);
			fY_ += fLineH_;
			uBeg_ = uEnd_ + 1;
		}
		_ctx.PopClipRect();
	}
} // namespace dxgui

// DxgMemobox.cpp
// WU 15 여러 줄 메모 칸 - 설계지시서 6-2 가 동작 정본이다. 입력은 묶인 std::wstring 에 바로 쓴다(커밋 단계 없음).
#include "DxgMemobox.h"
#include "DxgCaretStop.h"
#include "DxgKeys.h"

#include <algorithm>
#include <chrono>


namespace
{
	constexpr float kPadX_ = 4.0f;			// 좌우 안쪽 여백
	constexpr float kPadY_ = 4.0f;			// 위·아래 안쪽 여백
	constexpr float kBarW_ = 4.0f;			// 오른쪽 스크롤 표시 폭(글자 영역에서 제외)
	constexpr float kWheelLines_ = 3.0f;	// 휠 한 칸 = 3줄
	constexpr int kVkPrior_ = 0x21;			// VK_PRIOR(PageUp) - DxgKeys.h 에 없다
	constexpr int kVkNext_ = 0x22;			// VK_NEXT(PageDown)
	constexpr int kVkA_ = 0x41;
	constexpr int kVkC_ = 0x43;
	constexpr int kVkV_ = 0x56;
	constexpr int kVkX_ = 0x58;
	constexpr int kVkY_ = 0x59;
	constexpr int kVkZ_ = 0x5A;

	// 캐럿 깜박임(벽시계 1초 주기, 0.5초 켜짐부터) - 편집칸과 같은 주기. *_pBlink = 0 이면 포커스 직후라 지금 시각을 기준으로 저장한다.
	bool caret_on_(int* _pBlink)
	{
		const long long nTickMs_ = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		const int nNowMs_ = static_cast<int>(nTickMs_ & 0x3FFFFFFFll);
		if (*_pBlink == 0) { *_pBlink = nNowMs_ | 0x40000000; }
		return (((nNowMs_ - (*_pBlink & 0x3FFFFFFF)) & 0x3FFFFFFF) / 500) % 2 == 0;
	}

	bool isWordCh_(wchar_t _c) { return _c != L' ' && _c != L'\n'; }

	// 입력 정규화 - "\r\n"·"\r" -> '\n', '\t' -> ' ', 그 밖 0x20 미만은 버린다
	std::wstring normalize_(const std::wstring& _s)
	{
		std::wstring sOut_;
		sOut_.reserve(_s.size());
		for (size_t u_ = 0; u_ < _s.size(); ++u_)
		{
			const wchar_t c_ = _s[u_];
			if (c_ == L'\r')
			{
				sOut_.push_back(L'\n');
				if (u_ + 1 < _s.size() && _s[u_ + 1] == L'\n') { ++u_; }
			}
			else if (c_ == L'\t') { sOut_.push_back(L' '); }
			else if (c_ >= 0x20 || c_ == L'\n') { sOut_.push_back(c_); }
		}
		return sOut_;
	}

	// 클립보드로 내보낼 문자열 - '\n' -> "\r\n"
	std::wstring toClip_(const std::wstring& _s)
	{
		std::wstring sOut_;
		sOut_.reserve(_s.size() + 8);
		for (const wchar_t c_ : _s)
		{
			if (c_ == L'\n') { sOut_.push_back(L'\r'); }
			sOut_.push_back(c_);
		}
		return sOut_;
	}

	// 줄 시작에서 _uIdx 까지의 글자 폭 합
	template <class FW>
	float widthSum_(const std::wstring& _s, size_t _uBeg, size_t _uIdx, FW&& _fw)
	{
		float fSum_ = 0.0f;
		for (size_t u_ = _uBeg; u_ < _uIdx; u_ = dxgui::nextStop_(_s, u_)) { fSum_ += _fw(_s[u_]); }
		return fSum_;
	}

	// 줄 안에서 x(줄 시작 기준 px)에 가장 가까운 캐럿 자리. _uLast = 그 줄의 마지막 캐럿 자리
	template <class FW>
	size_t xToStop_(const std::wstring& _s, size_t _uBeg, size_t _uLast, float _fX, FW&& _fw)
	{
		float fAcc_ = 0.0f;
		size_t u_ = _uBeg;
		while (u_ < _uLast)
		{
			const float fW_ = _fw(_s[u_]);
			if (_fX < fAcc_ + fW_ * 0.5f) { return u_; }
			fAcc_ += fW_;
			u_ = dxgui::nextStop_(_s, u_);
		}
		return _uLast;
	}

	// 줄의 마지막 캐럿 자리. 자동 줄바꿈으로 끊긴 줄의 끝은 다음 줄 첫머리와 같은 자리라 한 글자 앞(공백 줄바꿈이면 공백 앞)으로 본다
	template <class VL>
	size_t lineLastStop_(const std::wstring& _s, const VL& _vL, size_t _uRow)
	{
		const size_t uEnd_ = _vL[_uRow].m_uEnd;
		const bool bSoft_ = (_uRow + 1 < _vL.size()) && (_vL[_uRow + 1].m_uBeg == uEnd_) && (uEnd_ > _vL[_uRow].m_uBeg);
		return bSoft_ ? dxgui::prevStop_(_s, uEnd_) : uEnd_;
	}
}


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
		m_fScrollY = 0.0f;
		m_fPrefX = -1.0f;
		m_bDragSel = false;
		m_vLines.clear();
		this->ClearUndo();
	}

	bool C_DXG_MEMOBOX::CanScroll() const
	{
		if (m_pText == nullptr || m_vLines.empty()) { return false; }
		return static_cast<float>(m_vLines.size()) * m_fLineH + kPadY_ * 2.0f > m_Rect.h + 0.5f;
	}

	void C_DXG_MEMOBOX::SetFocused(bool _b)
	{
		if (_b)
		{
			if (!m_bFocused) { m_bFocused = true; m_nBlinkCnt = 0; }
			const size_t uLen_ = (m_pText != nullptr) ? m_pText->size() : 0;
			m_uCaret = uLen_;		// Tab 진입 = 캐럿을 끝으로, 전체 선택 안 함
			m_uSelAnchor = uLen_;
			m_bDragSel = false;
			m_fPrefX = -1.0f;
			m_bCaretToView = true;
		}
		else if (m_bFocused)
		{
			m_bFocused = false;
			m_bDragSel = false;
			m_uSelAnchor = m_uCaret;
		}
	}

	float C_DXG_MEMOBOX::charW_(IDrawContext& _ctx, wchar_t _ch)
	{
		const auto it_ = m_mCharW.find(_ch);
		if (it_ != m_mCharW.end()) { return it_->second; }
		const wchar_t szCh_[2] = { _ch, L'\0' };
		const float fW_ = _ctx.MeasureText(m_hFont, szCh_, m_fFontScale).w;
		m_mCharW.emplace(_ch, fW_);
		return fW_;
	}

	// 텍스트·폭·글꼴·배율이 바뀔 때만 줄을 다시 나눈다. 글자 폭은 m_mCharW 캐시의 합이라 키 입력마다 전체 MeasureText 를 하지 않는다.
	// CEILING: 글자 폭 합(커닝 무시)으로 줄을 나눈다 - 캐럿 x 가 몇 px 어긋나면 줄 단위 MeasureText 로 올린다.
	// 서로게이트 쌍은 높은 쪽 한 글자의 폭으로 센다(쌍을 줄 사이에서 끊지 않는다).
	void C_DXG_MEMOBOX::relayout_(IDrawContext& _ctx, float _fTextW)
	{
		const bool bFontChanged_ = (m_hFont != m_hLayoutFont) || (m_fFontScale != m_fLayoutScale);
		if (bFontChanged_) { m_mCharW.clear(); }
		if (m_pText == nullptr)
		{
			m_vLines.clear();
			m_sLayoutText.clear();
		}
		else if (bFontChanged_ || m_vLines.empty() || _fTextW != m_fLayoutW || *m_pText != m_sLayoutText)
		{
			const std::wstring& s_ = *m_pText;
			m_vLines.clear();
			size_t uPara_ = 0;
			for (;;)
			{
				const size_t uNl_ = s_.find(L'\n', uPara_);
				const size_t uParaEnd_ = (uNl_ == std::wstring::npos) ? s_.size() : uNl_;
				size_t uBeg_ = uPara_;
				if (uBeg_ == uParaEnd_) { m_vLines.push_back(_LINE{ uBeg_, uBeg_ }); }
				while (uBeg_ < uParaEnd_)
				{
					float fW_ = 0.0f;
					size_t uI_ = uBeg_;
					size_t uWordBrk_ = std::wstring::npos;		// 마지막 공백 바로 뒤(낱말 경계)
					size_t uBrk_ = uParaEnd_;
					while (uI_ < uParaEnd_)
					{
						const size_t uNext_ = nextStop_(s_, uI_);
						const float fCw_ = this->charW_(_ctx, s_[uI_]);
						if (uI_ > uBeg_ && fW_ + fCw_ > _fTextW)
						{
							// 넘침 - 공백 하나는 줄 끝에 걸치게 두고, 아니면 마지막 낱말 경계, 낱말 경계가 없으면 글자 단위로 끊는다
							if (s_[uI_] == L' ') { uBrk_ = uNext_; }
							else { uBrk_ = (uWordBrk_ != std::wstring::npos) ? uWordBrk_ : uI_; }
							break;
						}
						fW_ += fCw_;
						if (s_[uI_] == L' ') { uWordBrk_ = uNext_; }
						uI_ = uNext_;
					}
					m_vLines.push_back(_LINE{ uBeg_, uBrk_ });
					uBeg_ = uBrk_;
				}
				if (uNl_ == std::wstring::npos) { break; }
				uPara_ = uNl_ + 1;
			}
			m_sLayoutText = s_;
		}
		m_fLayoutW = _fTextW;
		m_hLayoutFont = m_hFont;
		m_fLayoutScale = m_fFontScale;
	}

	// 텍스트 인덱스가 놓이는 보이는 줄. 자동 줄바꿈 경계 자리는 다음 줄 첫머리로 본다
	size_t C_DXG_MEMOBOX::lineOf_(size_t _uIdx) const
	{
		size_t uLo_ = 0;
		size_t uHi_ = m_vLines.size();
		while (uLo_ < uHi_)
		{
			const size_t uMid_ = uLo_ + (uHi_ - uLo_) / 2;
			if (m_vLines[uMid_].m_uBeg <= _uIdx) { uLo_ = uMid_ + 1; }
			else { uHi_ = uMid_; }
		}
		return (uLo_ > 0) ? uLo_ - 1 : 0;
	}

	// 칸 왼쪽 위 기준 좌표 -> 가장 가까운 캐럿 자리. relayout_ 이 모든 글자 폭을 캐시했으므로 캐시를 읽기만 한다(없으면 직접 측정).
	size_t C_DXG_MEMOBOX::hitTest_(IDrawContext& _ctx, float _fX, float _fY) const
	{
		if (m_pText == nullptr || m_vLines.empty() || m_fLineH <= 0.0f) { return 0; }
		const float fRowF_ = (_fY - kPadY_ + m_fScrollY) / m_fLineH;
		size_t uRow_ = 0;
		if (fRowF_ > 0.0f) { uRow_ = (std::min)(static_cast<size_t>(fRowF_), m_vLines.size() - 1); }
		const auto fwPeek_ = [this, &_ctx](wchar_t _ch) -> float
		{
			const auto it_ = m_mCharW.find(_ch);
			if (it_ != m_mCharW.end()) { return it_->second; }
			const wchar_t szCh_[2] = { _ch, L'\0' };
			return _ctx.MeasureText(m_hFont, szCh_, m_fFontScale).w;
		};
		return xToStop_(*m_pText, m_vLines[uRow_].m_uBeg, lineLastStop_(*m_pText, m_vLines, uRow_), _fX - kPadX_, fwPeek_);
	}

	// 선택을 입력으로 대체한다. 입력은 정규화하고 상한(UTF-16 단위)을 넘는 뒤쪽은 버린다 - 서로게이트 쌍은 쌍째 버린다.
	void C_DXG_MEMOBOX::insert_(const std::wstring& _s)
	{
		if (m_pText == nullptr) { return; }
		std::wstring sIn_ = normalize_(_s);
		if (sIn_.empty()) { return; }
		const size_t uLen_ = m_pText->size();
		const size_t uL_ = (std::min)((std::min)(m_uCaret, m_uSelAnchor), uLen_);
		const size_t uR_ = (std::min)((std::max)(m_uCaret, m_uSelAnchor), uLen_);
		const size_t uKeep_ = uLen_ - (uR_ - uL_);
		const size_t uRoom_ = (m_uMax > uKeep_) ? (m_uMax - uKeep_) : 0;
		if (sIn_.size() > uRoom_)
		{
			size_t uCut_ = uRoom_;
			if (uCut_ > 0 && isHi_(sIn_[uCut_ - 1]) && isLo_(sIn_[uCut_])) { --uCut_; }
			sIn_.resize(uCut_);
			if (sIn_.empty()) { return; }
		}
		m_pText->replace(uL_, uR_ - uL_, sIn_);
		m_uCaret = uL_ + sIn_.size();
		m_uSelAnchor = m_uCaret;
		m_fPrefX = -1.0f;
		m_bCaretToView = true;
	}

	void C_DXG_MEMOBOX::eraseSel_()
	{
		if (m_pText == nullptr || m_uCaret == m_uSelAnchor) { return; }
		const size_t uLen_ = m_pText->size();
		const size_t uL_ = (std::min)((std::min)(m_uCaret, m_uSelAnchor), uLen_);
		const size_t uR_ = (std::min)((std::max)(m_uCaret, m_uSelAnchor), uLen_);
		m_pText->erase(uL_, uR_ - uL_);
		m_uCaret = uL_;
		m_uSelAnchor = uL_;
		m_fPrefX = -1.0f;
		m_bCaretToView = true;
	}

	void C_DXG_MEMOBOX::Render(IDrawContext& _ctx, _DXG_POINT _origin)
	{
		if (!m_bVisible) { return; }
		const _DXG_RECT abs_ = this->AbsRect(_origin);
		m_fLineH = _ctx.GetFontHeight(m_hFont, m_fFontScale);
		const bool bLive_ = (m_pText != nullptr) && (m_fLineH > 0.0f);
		const float fTextW_ = (std::max)(1.0f, abs_.w - kPadX_ * 2.0f - kBarW_);
		const auto fw_ = [this, &_ctx](wchar_t _ch) -> float { return this->charW_(_ctx, _ch); };

		if (bLive_)
		{
			std::wstring& s_ = *m_pText;
			// 바깥에서 텍스트가 바뀌었을 수 있다 - 캐럿·앵커를 길이로 자르고 서로게이트 쌍 가운데면 쌍 앞으로 당긴다
			m_uCaret = snapStop_(s_, (std::min)(m_uCaret, s_.size()));
			m_uSelAnchor = snapStop_(s_, (std::min)(m_uSelAnchor, s_.size()));
			this->relayout_(_ctx, fTextW_);

			if (m_bEnabled)
			{
				// 마우스 - 더블클릭(낱말) / 클릭(캐럿, Shift 면 선택 확장) / 칸 밖 클릭(포커스 해제) / 끌기(선택)
				const bool bHover_ = _ctx.IsMouseHovered(abs_);
				const _DXG_POINT ptM_ = _ctx.GetMousePos();
				const float fMx_ = ptM_.x - abs_.x;
				const float fMy_ = ptM_.y - abs_.y;
				if (bHover_ && _ctx.IsMouseDoubleClicked(DXG_MOUSE_LEFT))
				{
					if (!m_bFocused) { m_bFocused = true; m_nBlinkCnt = 0; }
					const size_t uHit_ = this->hitTest_(_ctx, fMx_, fMy_);
					size_t uBeg_ = uHit_;
					size_t uEnd_ = uHit_;
					while (uBeg_ > 0 && isWordCh_(s_[uBeg_ - 1])) { --uBeg_; }
					while (uEnd_ < s_.size() && isWordCh_(s_[uEnd_])) { ++uEnd_; }
					m_uSelAnchor = uBeg_;
					m_uCaret = uEnd_;
					m_bDragSel = false;
					m_fPrefX = -1.0f;
				}
				else if (_ctx.IsMouseClicked(DXG_MOUSE_LEFT))
				{
					if (bHover_)
					{
						const bool bWasFocused_ = m_bFocused;
						const bool bShiftClick_ = _ctx.IsKeyDown(DXG_VK_SHIFT);
						if (!m_bFocused) { m_bFocused = true; m_nBlinkCnt = 0; }
						const size_t uHit_ = this->hitTest_(_ctx, fMx_, fMy_);
						m_uCaret = uHit_;
						if (!(bShiftClick_ && bWasFocused_)) { m_uSelAnchor = uHit_; }
						m_bDragSel = true;
						m_fPrefX = -1.0f;
					}
					else if (m_bFocused)
					{
						m_bFocused = false;
						m_bDragSel = false;
						m_uSelAnchor = m_uCaret;
					}
				}
				if (m_bDragSel && m_bFocused && _ctx.IsMouseDown(DXG_MOUSE_LEFT))
				{
					// 칸 밖으로 끌면 한 줄씩 따라 스크롤된다
					const float fDragY_ = (std::min)((std::max)(fMy_, -m_fLineH * 0.5f), abs_.h + m_fLineH * 0.5f);
					const size_t uHit_ = this->hitTest_(_ctx, fMx_, fDragY_);
					if (uHit_ != m_uCaret)
					{
						m_uCaret = uHit_;
						m_fPrefX = -1.0f;
						if (fMy_ < 0.0f || fMy_ > abs_.h) { m_bCaretToView = true; }
					}
				}
				if (_ctx.IsMouseReleased(DXG_MOUSE_LEFT)) { m_bDragSel = false; }

				// 휠 - 칸 위에 마우스가 있고 스크롤할 줄이 있을 때만 한 칸에 3줄
				const float fWheel_ = _ctx.GetWheelDelta();
				if (fWheel_ != 0.0f && bHover_ && this->CanScroll()) { m_fScrollY -= fWheel_ * m_fLineH * kWheelLines_; }
			}

			if (m_bFocused && m_bEnabled)
			{
				const bool bCtrl_ = _ctx.IsKeyDown(DXG_VK_CONTROL);
				const bool bShift_ = _ctx.IsKeyDown(DXG_VK_SHIFT);
				const auto bSel_ = [this]() -> bool { return m_uCaret != m_uSelAnchor; };
				const auto selText_ = [this, &s_]() -> std::wstring
				{
					const size_t uL_ = (std::min)(m_uCaret, m_uSelAnchor);
					const size_t uR_ = (std::max)(m_uCaret, m_uSelAnchor);
					return s_.substr(uL_, uR_ - uL_);
				};

				m_Undo.Begin(s_, m_uCaret);
				E_DXG_EDIT_OP eOp_ = E_DXG_EDIT_OP::OTHER;
				int nOps_ = 0;
				const auto op_ = [&eOp_, &nOps_](E_DXG_EDIT_OP _e) { eOp_ = (++nOps_ > 1) ? E_DXG_EDIT_OP::OTHER : _e; };	// 한 프레임에 편집이 겹치면 따로 한 단계
				// 글자 입력(IME 확정 포함)
				const auto takeText_ = [&]()
				{
					const wchar_t* pTxt_ = _ctx.PollTextInput();
					if (pTxt_ == nullptr) { return; }
					std::wstring sTyped_;
					for (const wchar_t* pCh_ = pTxt_; *pCh_ != L'\0'; ++pCh_)
					{
						if (*pCh_ >= 0x20) { sTyped_.push_back(*pCh_); }
					}
					if (sTyped_.empty()) { return; }
					op_(bSel_() ? E_DXG_EDIT_OP::OTHER : E_DXG_EDIT_OP::TYPE);
					this->insert_(sTyped_);
				};
				// 조합 중에 Ctrl+A 를 누르면 확정된 한글이 같은 프레임에 온다. 먼저 넣지 않으면 전체 선택을 그 글자가 덮어써 글이 다 지워진다
				const bool bTextFirst_ = bCtrl_ && !_ctx.IsKeyPressed(kVkC_) && !_ctx.IsKeyPressed(kVkX_);	// 복사·잘라내기는 보이는 선택이 대상이라 글자를 뒤에 넣는다
				if (bTextFirst_) { takeText_(); }

				// 전체 선택 / 복사 / 잘라내기 / 붙여넣기 - 복사·잘라내기는 CRLF, 붙여넣기 정규화는 insert_ 가 한다
				if (bCtrl_ && _ctx.IsKeyPressed(kVkA_))
				{
					m_uSelAnchor = 0;
					m_uCaret = s_.size();
					m_fPrefX = -1.0f;
				}
				if (bCtrl_ && _ctx.IsKeyPressed(kVkC_) && bSel_())
				{
					_ctx.SetClipboardText(toClip_(selText_()).c_str());
				}
				if (bCtrl_ && _ctx.IsKeyPressed(kVkX_) && bSel_())
				{
					if (_ctx.TrySetClipboardText(toClip_(selText_()).c_str())) { op_(E_DXG_EDIT_OP::OTHER); this->eraseSel_(); }	// 복사에 실패하면 글을 남긴다
				}
				if (bCtrl_ && _ctx.IsKeyPressed(kVkV_))
				{
					const wchar_t* pClip_ = _ctx.GetClipboardText();
					if (pClip_ != nullptr) { op_(E_DXG_EDIT_OP::OTHER); this->insert_(std::wstring(pClip_)); }
				}

				// Backspace / Delete - 선택 삭제, 없으면 앞·뒤 한 글자(서로게이트 쌍은 쌍째, 줄바꿈 글자면 줄이 합쳐진다)
				if (_ctx.IsKeyPressed(DXG_VK_BACK))
				{
					op_(bSel_() ? E_DXG_EDIT_OP::OTHER : E_DXG_EDIT_OP::ERASE);
					if (bSel_()) { this->eraseSel_(); }
					else if (m_uCaret > 0)
					{
						const size_t uFrom_ = prevStop_(s_, m_uCaret);
						s_.erase(uFrom_, m_uCaret - uFrom_);
						m_uCaret = uFrom_;
						m_uSelAnchor = uFrom_;
						m_fPrefX = -1.0f;
						m_bCaretToView = true;
					}
				}
				if (_ctx.IsKeyPressed(DXG_VK_DELETE))
				{
					op_(bSel_() ? E_DXG_EDIT_OP::OTHER : E_DXG_EDIT_OP::ERASE);
					if (bSel_()) { this->eraseSel_(); }
					else if (m_uCaret < s_.size())
					{
						s_.erase(m_uCaret, nextStop_(s_, m_uCaret) - m_uCaret);
						m_fPrefX = -1.0f;
						m_bCaretToView = true;
					}
				}

				// 글자 입력(IME 확정 포함) 먼저, 같은 프레임의 Enter 는 그 뒤에 - 한글 조합 확정 + Enter = "한" + 줄바꿈
				if (!bTextFirst_) { takeText_(); }
				if (_ctx.IsKeyPressed(DXG_VK_RETURN)) { op_(E_DXG_EDIT_OP::OTHER); this->insert_(std::wstring(L"\n")); }
				m_Undo.End(s_, m_uCaret, eOp_);

				// 되돌리기 / 다시 하기
				if (bCtrl_ && (_ctx.IsKeyPressed(kVkZ_) ? m_Undo.Undo(&s_, &m_uCaret) : (_ctx.IsKeyPressed(kVkY_) && m_Undo.Redo(&s_, &m_uCaret))))
				{
					m_uSelAnchor = m_uCaret;
					m_fPrefX = -1.0f;
					m_bCaretToView = true;
				}

				// 이동 키는 편집으로 바뀐 줄 배치를 기준으로 한다
				this->relayout_(_ctx, fTextW_);
				const size_t uRows_ = m_vLines.size();
				const auto moveCaret_ = [this, bShift_](size_t _uTo)
				{
					m_uCaret = _uTo;
					if (!bShift_) { m_uSelAnchor = _uTo; }
					m_bCaretToView = true;
				};
				// 보이는 줄 위·아래(자동 줄바꿈 포함) - x 는 m_fPrefX 를 유지하고 짧은 줄이면 그 줄 끝, 첫 줄 위 = 맨 앞, 끝 줄 아래 = 맨 끝
				const auto moveVert_ = [&](long long _nDelta)
				{
					const size_t uCur_ = this->lineOf_(m_uCaret);
					if (m_fPrefX < 0.0f) { m_fPrefX = widthSum_(s_, m_vLines[uCur_].m_uBeg, m_uCaret, fw_); }
					const long long nTgt_ = static_cast<long long>(uCur_) + _nDelta;
					const long long nRows_ = static_cast<long long>(uRows_);
					if (nTgt_ < 0 && uCur_ == 0) { m_fPrefX = -1.0f; moveCaret_(0); }
					else if (nTgt_ >= nRows_ && uCur_ + 1 == uRows_) { m_fPrefX = -1.0f; moveCaret_(s_.size()); }
					else
					{
						const size_t uRow_ = static_cast<size_t>((std::min)((std::max)(nTgt_, 0ll), nRows_ - 1));
						moveCaret_(xToStop_(s_, m_vLines[uRow_].m_uBeg, lineLastStop_(s_, m_vLines, uRow_), m_fPrefX, fw_));
					}
				};

				if (_ctx.IsKeyPressed(DXG_VK_LEFT))
				{
					if (!bShift_ && bSel_()) { moveCaret_((std::min)(m_uCaret, m_uSelAnchor)); }
					else if (m_uCaret > 0) { moveCaret_(prevStop_(s_, m_uCaret)); }
					m_fPrefX = -1.0f;
				}
				if (_ctx.IsKeyPressed(DXG_VK_RIGHT))
				{
					if (!bShift_ && bSel_()) { moveCaret_((std::max)(m_uCaret, m_uSelAnchor)); }
					else if (m_uCaret < s_.size()) { moveCaret_(nextStop_(s_, m_uCaret)); }
					m_fPrefX = -1.0f;
				}
				if (_ctx.IsKeyPressed(DXG_VK_UP)) { moveVert_(-1); }
				if (_ctx.IsKeyPressed(DXG_VK_DOWN)) { moveVert_(1); }
				if (_ctx.IsKeyPressed(kVkPrior_) || _ctx.IsKeyPressed(kVkNext_))
				{
					const long long nPage_ = (std::max)(1ll, static_cast<long long>((abs_.h - kPadY_ * 2.0f) / m_fLineH));
					if (_ctx.IsKeyPressed(kVkPrior_)) { moveVert_(-nPage_); }
					if (_ctx.IsKeyPressed(kVkNext_)) { moveVert_(nPage_); }
				}
				if (_ctx.IsKeyPressed(DXG_VK_HOME))
				{
					moveCaret_(bCtrl_ ? 0 : m_vLines[this->lineOf_(m_uCaret)].m_uBeg);
					m_fPrefX = -1.0f;
				}
				if (_ctx.IsKeyPressed(DXG_VK_END))
				{
					moveCaret_(bCtrl_ ? s_.size() : lineLastStop_(s_, m_vLines, this->lineOf_(m_uCaret)));
					m_fPrefX = -1.0f;
				}
			}
		}

		// 스크롤 - 캐럿이 바뀐 프레임에 캐럿 줄이 칸 안에 들게 맞춘다. 텍스트·칸 높이가 줄어도 범위를 벗어나지 않게 자른다.
		float fMaxScroll_ = 0.0f;
		if (bLive_)
		{
			const float fContentH_ = static_cast<float>(m_vLines.size()) * m_fLineH + kPadY_ * 2.0f;
			fMaxScroll_ = (std::max)(0.0f, fContentH_ - abs_.h);
			if (m_bCaretToView)
			{
				if (m_bFocused)
				{
					const float fTop_ = kPadY_ + static_cast<float>(this->lineOf_(m_uCaret)) * m_fLineH;
					const float fBot_ = fTop_ + m_fLineH;
					if (fTop_ < m_fScrollY + kPadY_) { m_fScrollY = fTop_ - kPadY_; }
					else if (fBot_ > m_fScrollY + abs_.h - kPadY_) { m_fScrollY = fBot_ + kPadY_ - abs_.h; }
				}
				m_bCaretToView = false;
			}
			m_fScrollY = (std::min)((std::max)(m_fScrollY, 0.0f), fMaxScroll_);
		}

		// 그리기: 배경/테두리/[선택]/글자/[조합]/캐럿/스크롤 표시
		const bool bFocus_ = m_bFocused && m_bEnabled;
		_ctx.FillRect(abs_, m_bEnabled ? m_BgColor : _DXG_COLOR(0xFFEDEFF2u));	// 비활성 = 회색 배경
		_ctx.DrawRectOutline(abs_, bFocus_ ? m_BorderFocusColor : m_BorderColor, bFocus_ ? 2.0f : 1.0f);
		if (!bLive_) { return; }

		const std::wstring& sShow_ = *m_pText;
		const size_t uRows_ = m_vLines.size();
		const float fX0_ = abs_.x + kPadX_;
		const auto rowY_ = [&](size_t _uRow) -> float { return abs_.y + kPadY_ + static_cast<float>(_uRow) * m_fLineH - m_fScrollY; };
		const size_t uSelL_ = (std::min)(m_uCaret, m_uSelAnchor);
		const size_t uSelR_ = (std::max)(m_uCaret, m_uSelAnchor);
		const bool bHasSel_ = bFocus_ && (uSelL_ != uSelR_);
		const _DXG_COLOR colText_ = m_bEnabled ? m_TextColor : _DXG_COLOR(0xFFAAB2BEu);	// 비활성 = 회색 글자

		_ctx.PushClipRect(abs_);
		if (sShow_.empty() && !m_bFocused && !m_sHint.empty())
		{
			_ctx.DrawText(m_hFont, _DXG_POINT(fX0_, abs_.y + kPadY_), m_sHint.c_str(), m_HintColor, m_fFontScale);
		}

		const float fTopF_ = (m_fScrollY - kPadY_) / m_fLineH;
		const float fBotF_ = (m_fScrollY + abs_.h - kPadY_) / m_fLineH;
		const size_t uLastRow_ = (fBotF_ > 0.0f) ? (std::min)(static_cast<size_t>(fBotF_), uRows_ - 1) : 0;
		const size_t uFirstRow_ = (fTopF_ > 0.0f) ? (std::min)(static_cast<size_t>(fTopF_), uLastRow_) : 0;
		for (size_t uRow_ = uFirstRow_; uRow_ <= uLastRow_; ++uRow_)
		{
			const _LINE& rLine_ = m_vLines[uRow_];
			const float fY_ = rowY_(uRow_);
			if (bHasSel_)
			{
				// 줄바꿈 글자(하드 줄끝)까지 선택에 들면 줄 끝에 4px 를 더 칠한다
				const bool bHard_ = (uRow_ + 1 < uRows_) && (m_vLines[uRow_ + 1].m_uBeg == rLine_.m_uEnd + 1);
				const bool bNl_ = bHard_ && uSelL_ <= rLine_.m_uEnd && uSelR_ > rLine_.m_uEnd;
				const size_t uA_ = (std::min)((std::max)(uSelL_, rLine_.m_uBeg), rLine_.m_uEnd);
				const size_t uB_ = (std::min)((std::max)(uSelR_, rLine_.m_uBeg), rLine_.m_uEnd);
				if (uA_ < uB_ || bNl_)
				{
					const float fXa_ = widthSum_(sShow_, rLine_.m_uBeg, uA_, fw_);
					const float fXb_ = widthSum_(sShow_, rLine_.m_uBeg, uB_, fw_) + (bNl_ ? 4.0f : 0.0f);
					_ctx.FillRect(_DXG_RECT(fX0_ + fXa_, fY_, fXb_ - fXa_, m_fLineH), _DXG_COLOR(0xFFB5D2FFu));
				}
			}
			if (rLine_.m_uEnd > rLine_.m_uBeg)
			{
				const std::wstring sLine_ = sShow_.substr(rLine_.m_uBeg, rLine_.m_uEnd - rLine_.m_uBeg);
				_ctx.DrawText(m_hFont, _DXG_POINT(fX0_, fY_), sLine_.c_str(), colText_, m_fFontScale);
			}
		}

		if (bFocus_)
		{
			const size_t uCaretRow_ = this->lineOf_(m_uCaret);
			const float fCx_ = fX0_ + widthSum_(sShow_, m_vLines[uCaretRow_].m_uBeg, m_uCaret, fw_);
			const float fCy_ = rowY_(uCaretRow_);
			// IME 조합 중(미확정) 글자 - 캐럿 자리에 밑줄로 덮어 그린다. 바인딩 텍스트는 확정(PollTextInput) 전까지 바뀌지 않는다.
			float fCompW_ = 0.0f;
			const wchar_t* pComp_ = _ctx.PollComposition();
			if (pComp_ != nullptr && pComp_[0] != L'\0')
			{
				fCompW_ = _ctx.MeasureText(m_hFont, pComp_, m_fFontScale).w;
				_ctx.FillRect(_DXG_RECT(fCx_, fCy_, fCompW_, m_fLineH), m_BgColor);
				_ctx.DrawText(m_hFont, _DXG_POINT(fCx_, fCy_), pComp_, m_BorderFocusColor, m_fFontScale);
				_ctx.DrawLine(_DXG_POINT(fCx_, fCy_ + m_fLineH - 1.0f), _DXG_POINT(fCx_ + fCompW_, fCy_ + m_fLineH - 1.0f), m_BorderFocusColor, 1.0f);
			}
			// 캐럿은 선택이 없을 때만(선택 중엔 하이라이트로 대체)
			if (caret_on_(&m_nBlinkCnt) && !bHasSel_)
			{
				_ctx.FillRect(_DXG_RECT(fCx_ + fCompW_, fCy_, 1.0f, m_fLineH), m_BorderFocusColor);
			}
		}

		// 오른쪽 안쪽 스크롤 표시(위치 = 비율, 끌기 없음)
		if (fMaxScroll_ > 0.0f)
		{
			const float fTrackH_ = abs_.h - 2.0f;
			const float fContentH_ = static_cast<float>(uRows_) * m_fLineH + kPadY_ * 2.0f;
			const float fThumbH_ = (std::min)((std::max)(fTrackH_ * abs_.h / fContentH_, 12.0f), fTrackH_);
			const float fThumbY_ = abs_.y + 1.0f + (m_fScrollY / fMaxScroll_) * (fTrackH_ - fThumbH_);
			_ctx.FillRect(_DXG_RECT(abs_.x + abs_.w - kBarW_ - 1.0f, fThumbY_, kBarW_, fThumbH_), _DXG_COLOR(0xFFB4BCC8u));
		}
		_ctx.PopClipRect();
	}
} // namespace dxgui

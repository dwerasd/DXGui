// DxgSpinner.cpp
#include "DxgSpinner.h"
#include "DxgKeys.h"

#include <cstdio>
#include <cwchar>
#include <cstdlib>
#include <chrono>


namespace
{
	// 캐럿 깜박임(벽시계 1초 주기, 0.5초 켜짐부터) - DxgEditbox.cpp caret_on_ 과 같은 규칙.
	// *_pBlink = 0 이면 포커스 직후 - 지금 시각(ms 하위 30비트)을 기준으로 저장하고 비트 30 을 세워 0 과 구별한다.
	bool caret_on_(int* _pBlink)
	{
		const long long nTickMs_ = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		const int nNowMs_ = static_cast<int>(nTickMs_ & 0x3FFFFFFFll);
		if (*_pBlink == 0) { *_pBlink = nNowMs_ | 0x40000000; }
		return (((nNowMs_ - (*_pBlink & 0x3FFFFFFF)) & 0x3FFFFFFF) / 500) % 2 == 0;
	}
}

namespace dxgui
{

	void C_DXG_SPINNER::load_()
	{
		wchar_t b[32]{}; ::swprintf_s(b, L"%d", *m_pData);
		m_sBuf = b;
		m_sLoaded = m_sBuf;
		m_bDotStop = false;
	}

	void C_DXG_SPINNER::commitBuf_()
	{
		if (m_pData == nullptr || m_sBuf == m_sLoaded) { return; }
		m_sLoaded = m_sBuf;
		const long long v = static_cast<long long>(::wcstol(m_sBuf.c_str(), nullptr, 10));
		long long c = v;
		if (c < m_nMin) { c = m_nMin; }
		if (c > m_nMax) { c = m_nMax; }
		this->setValue_(static_cast<int>(c));
	}

	// 포커스 순회(Tab) 진입/이탈 — 매니저가 호출. 진입=값 적재+전체선택, 이탈=커밋.
	void C_DXG_SPINNER::SetFocused(bool _b)
	{
		if (_b)
		{
			if (!m_bFocused && m_pData != nullptr)
			{
				this->load_(); m_bFocused = true; m_nBlink = 0;
			}
			m_uSelAnchor = 0; m_uCaret = m_sBuf.size();	// Tab 진입 = 전체선택
			m_bDragSel = false;
		}
		else if (m_bFocused)
		{
			this->commitBuf_(); m_bFocused = false; m_bDragSel = false;
		}
	}

	void C_DXG_SPINNER::Render(IDrawContext& _ctx, _DXG_POINT _origin)
	{
		if (!m_bVisible) { return; }

		// 포커스만 있고 고치지 않은 동안 밖에서 바뀐 값은 바로 보인다(편집칸과 같은 규칙).
		if (m_bFocused && m_pData != nullptr && m_sBuf == m_sLoaded && std::to_wstring(*m_pData) != m_sLoaded)
		{
			const bool bAll_ = (m_uSelAnchor == 0 && m_uCaret == m_sBuf.size());
			this->load_();
			if (bAll_) { m_uCaret = m_sBuf.size(); }
		}

		const _DXG_RECT abs_ = AbsRect(_origin);
		const float fBtnW = 18.0f;
		const float fHalf = abs_.h * 0.5f;
		const _DXG_RECT textR_(abs_.x, abs_.y, abs_.w - fBtnW, abs_.h);
		const _DXG_RECT upR_(abs_.x + abs_.w - fBtnW, abs_.y, fBtnW, fHalf);
		const _DXG_RECT dnR_(abs_.x + abs_.w - fBtnW, abs_.y + fHalf, fBtnW, abs_.h - fHalf);

		// 배경 + 테두리(포커스 강조).
		_ctx.FillRect(abs_, m_BgColor);
		_ctx.DrawRectOutline(abs_, m_bFocused ? m_BorderFocusColor : m_BorderColor, m_bFocused ? 2.0f : 1.0f);

		const float fTx0 = abs_.x + 6.0f;	// 텍스트 좌측 기준 X

		// 캐럿 인덱스 → 픽셀 X(텍스트 좌측 기준). 부분문자열 측정.
		auto caretX_ = [&](size_t _i) -> float
		{
			if (m_hFont == INVALID_FONT || _i == 0 || m_sBuf.empty()) { return 0.0f; }
			if (_i > m_sBuf.size()) { _i = m_sBuf.size(); }
			return _ctx.MeasureText(m_hFont, m_sBuf.substr(0, _i).c_str(), m_fFontScale).w;
		};
		// 로컬 X → 가장 가까운 문자 경계 인덱스.
		auto hitIdx_ = [&](float _localX) -> size_t
		{
			size_t uBest_ = 0;
			float  fBestD_ = (_localX < 0.0f) ? -_localX : _localX;
			for (size_t i_ = 1; i_ <= m_sBuf.size(); ++i_)
			{
				const float fW_ = caretX_(i_);
				const float fD_ = (_localX < fW_) ? (fW_ - _localX) : (_localX - fW_);
				if (fD_ <= fBestD_) { fBestD_ = fD_; uBest_ = i_; }
			}
			return uBest_;
		};

		// ── 입력(버튼 / 텍스트 포커스+캐럿 / 더블클릭 전체선택 / 드래그선택 / 외부 클릭 커밋) ──
		const bool bHovUp = _ctx.IsMouseHovered(upR_);
		const bool bHovDn = _ctx.IsMouseHovered(dnR_);
		if (m_bEnabled && _ctx.IsMouseHovered(textR_) && _ctx.IsMouseDoubleClicked(DXG_MOUSE_LEFT))
		{
			if (!m_bFocused && m_pData != nullptr)
			{
				this->load_(); m_bFocused = true; m_nBlink = 0;
			}
			m_uSelAnchor = 0; m_uCaret = m_sBuf.size();	// 전체선택
			m_bDragSel = false;
			m_bDotStop = false;
		}
		else if (m_bEnabled && _ctx.IsMouseClicked(DXG_MOUSE_LEFT))
		{
			if (bHovUp)      { this->step_(+1); }
			else if (bHovDn) { this->step_(-1); }
			else if (_ctx.IsMouseHovered(textR_))
			{
				const bool bWasFocused_ = m_bFocused;
				const bool bShiftClick_ = _ctx.IsKeyDown(DXG_VK_SHIFT);
				if (!m_bFocused && m_pData != nullptr)
				{
					this->load_(); m_bFocused = true; m_nBlink = 0;
				}
				m_bDotStop = false;
				const size_t uHit_ = hitIdx_(_ctx.GetMousePos().x - fTx0);
				m_uCaret = uHit_;
				if (!(bShiftClick_ && bWasFocused_)) { m_uSelAnchor = uHit_; }	// Shift+클릭 → 앵커 유지(확장)
				m_bDragSel = true;
			}
			else if (m_bFocused) { this->commitBuf_(); m_bFocused = false; m_bDragSel = false; }	// 외부 클릭 커밋
		}
		// 드래그 중 — 앵커 고정, 캐럿이 마우스를 따라가며 범위 확장.
		if (m_bDragSel && m_bFocused && _ctx.IsMouseDown(DXG_MOUSE_LEFT))
		{
			m_uCaret = hitIdx_(_ctx.GetMousePos().x - fTx0);
		}
		if (_ctx.IsMouseReleased(DXG_MOUSE_LEFT)) { m_bDragSel = false; }

		// 캐럿/앵커 클램프 후 선택범위 산출.
		if (m_uCaret > m_sBuf.size())     { m_uCaret = m_sBuf.size(); }
		if (m_uSelAnchor > m_sBuf.size()) { m_uSelAnchor = m_sBuf.size(); }
		const size_t uSelL_ = (m_uSelAnchor < m_uCaret) ? m_uSelAnchor : m_uCaret;
		const size_t uSelR_ = (m_uSelAnchor < m_uCaret) ? m_uCaret : m_uSelAnchor;
		const bool   bHasSel_ = (uSelL_ != uSelR_);

		// 표시 문자열(포커스=버퍼 / 아니면 값).
		wchar_t szVal[32]{};
		if (m_pData != nullptr) { ::swprintf_s(szVal, L"%d", *m_pData); }
		const std::wstring sShow = m_bFocused ? m_sBuf : std::wstring(szVal);
		const float fFontH = _ctx.GetFontHeight(m_hFont, m_fFontScale);
		const float fTy = abs_.y + (abs_.h - fFontH) * 0.5f;
		if (m_hFont != INVALID_FONT && !sShow.empty())
		{
			_ctx.PushClipRect(textR_);
			if (m_bFocused && bHasSel_)	// 선택 하이라이트(텍스트 뒤)
			{
				const float fXL_ = caretX_(uSelL_);
				const float fXR_ = caretX_(uSelR_);
				_ctx.FillRect(_DXG_RECT(fTx0 + fXL_, fTy, fXR_ - fXL_, fFontH), _DXG_COLOR(0xFFB5D2FFu));
			}
			_ctx.DrawText(m_hFont, _DXG_POINT(fTx0, fTy), sShow.c_str(), m_TextColor, m_fFontScale);
			_ctx.PopClipRect();
		}
		// 캐럿(선택범위 없을 때만).
		if (m_bFocused)
		{
			if (caret_on_(&m_nBlink) && !bHasSel_)		// 벽시계 깜박임 - 입력 없는 창의 0.1초 그리기에서도 1초 주기
			{
				_ctx.FillRect(_DXG_RECT(fTx0 + caretX_(m_uCaret), fTy, 2.0f, fFontH), m_BorderFocusColor);
			}
		}

		// ── 키 입력(포커스 시) ──
		if (m_bFocused && m_bEnabled)
		{
			const bool bCtrl_  = _ctx.IsKeyDown(DXG_VK_CONTROL);
			const bool bShift_ = _ctx.IsKeyDown(DXG_VK_SHIFT);

			// 소수부 버리기는 다른 편집·이동 키나 선택 교체가 오면 끝난다.
			if (bHasSel_ || (bCtrl_ && _ctx.IsKeyPressed('V'))
				|| _ctx.IsKeyPressed(DXG_VK_BACK) || _ctx.IsKeyPressed(DXG_VK_DELETE)
				|| _ctx.IsKeyPressed(DXG_VK_LEFT) || _ctx.IsKeyPressed(DXG_VK_RIGHT)
				|| _ctx.IsKeyPressed(DXG_VK_HOME) || _ctx.IsKeyPressed(DXG_VK_END)) { m_bDotStop = false; }

			// 클립보드 — Ctrl+C/X/V(숫자/부호만 필터).
			if (bCtrl_ && _ctx.IsKeyPressed('C') && bHasSel_)
			{
				_ctx.SetClipboardText(m_sBuf.substr(uSelL_, uSelR_ - uSelL_).c_str());
			}
			if (bCtrl_ && _ctx.IsKeyPressed('X') && bHasSel_)
			{
				if (_ctx.TrySetClipboardText(m_sBuf.substr(uSelL_, uSelR_ - uSelL_).c_str()))	// 복사에 실패하면 글을 남긴다
				{
					m_sBuf.erase(uSelL_, uSelR_ - uSelL_); m_uCaret = uSelL_; m_uSelAnchor = uSelL_;
				}
			}
			if (bCtrl_ && _ctx.IsKeyPressed('V'))
			{
				const wchar_t* pClip_ = _ctx.GetClipboardText();
				if (pClip_ != nullptr)
				{
					if (uSelL_ != uSelR_) { m_sBuf.erase(uSelL_, uSelR_ - uSelL_); m_uCaret = uSelL_; m_uSelAnchor = uSelL_; }
					for (const wchar_t c : std::wstring(pClip_))
					{
						if (c == L'.') { break; }	// 정수 칸 - 소수부를 이어 붙이면 72000.0 이 720000 이 된다
						const bool bDigit_ = (c >= L'0' && c <= L'9');
						const bool bSign_  = (c == L'-' && m_uCaret == 0 && m_sBuf.find(L'-') == std::wstring::npos);
						if (bDigit_ || bSign_) { m_sBuf.insert(m_uCaret, 1, c); ++m_uCaret; }
					}
					m_uSelAnchor = m_uCaret;
				}
			}

			if (_ctx.IsKeyPressed(DXG_VK_BACK))
			{
				if (bHasSel_) { m_sBuf.erase(uSelL_, uSelR_ - uSelL_); m_uCaret = uSelL_; m_uSelAnchor = uSelL_; }
				else if (m_uCaret > 0) { m_sBuf.erase(m_uCaret - 1, 1); --m_uCaret; m_uSelAnchor = m_uCaret; }
			}
			if (_ctx.IsKeyPressed(DXG_VK_DELETE))
			{
				if (bHasSel_) { m_sBuf.erase(uSelL_, uSelR_ - uSelL_); m_uCaret = uSelL_; m_uSelAnchor = uSelL_; }
				else if (m_uCaret < m_sBuf.size()) { m_sBuf.erase(m_uCaret, 1); }
			}
			const wchar_t* pTxt = _ctx.PollTextInput();
			if (pTxt != nullptr)
			{
				if (bHasSel_) { m_sBuf.erase(uSelL_, uSelR_ - uSelL_); m_uCaret = uSelL_; m_uSelAnchor = uSelL_; }
				const std::wstring sN(pTxt);
				for (const wchar_t c : sN)
				{
					if (c == L'.') { m_bDotStop = true; }
					if (m_bDotStop) { break; }	// 소수부 - 다음 프레임에 이어 친 것까지 버린다
					const bool bDigit_ = (c >= L'0' && c <= L'9');
					const bool bSign_  = (c == L'-' && m_uCaret == 0 && m_sBuf.find(L'-') == std::wstring::npos);
					if (bDigit_ || bSign_) { m_sBuf.insert(m_uCaret, 1, c); ++m_uCaret; }
				}
				m_uSelAnchor = m_uCaret;
			}
			if (_ctx.IsKeyPressed(DXG_VK_LEFT)  && m_uCaret > 0)            { --m_uCaret; if (!bShift_) { m_uSelAnchor = m_uCaret; } }
			if (_ctx.IsKeyPressed(DXG_VK_RIGHT) && m_uCaret < m_sBuf.size()) { ++m_uCaret; if (!bShift_) { m_uSelAnchor = m_uCaret; } }
			if (_ctx.IsKeyPressed(DXG_VK_HOME)) { m_uCaret = 0; if (!bShift_) { m_uSelAnchor = 0; } }
			if (_ctx.IsKeyPressed(DXG_VK_END))  { m_uCaret = m_sBuf.size(); if (!bShift_) { m_uSelAnchor = m_uCaret; } }
			if (_ctx.IsKeyPressed(DXG_VK_RETURN))	// Tab 은 매니저가 포커스 순회로 소유
			{
				this->commitBuf_(); m_bFocused = false;
			}
		}

		// ── 버튼(배경/분리선/화살표) ──
		_ctx.FillRect(upR_, bHovUp ? m_BtnHover : m_BtnBg);
		_ctx.FillRect(dnR_, bHovDn ? m_BtnHover : m_BtnBg);
		_ctx.DrawLine(_DXG_POINT(upR_.x, abs_.y), _DXG_POINT(upR_.x, abs_.y + abs_.h), m_BorderColor, 1.0f);
		_ctx.DrawLine(_DXG_POINT(upR_.x, abs_.y + fHalf), _DXG_POINT(abs_.x + abs_.w, abs_.y + fHalf), m_BorderColor, 1.0f);

		const float fUx = upR_.x + fBtnW * 0.5f, fUy = upR_.y + upR_.h * 0.5f;
		const _DXG_POINT triUp[3] = { { fUx - 4.0f, fUy + 2.0f }, { fUx + 4.0f, fUy + 2.0f }, { fUx, fUy - 3.0f } };
		_ctx.FillTriangle(triUp, m_ArrowColor);
		const float fDx = dnR_.x + fBtnW * 0.5f, fDy = dnR_.y + dnR_.h * 0.5f;
		const _DXG_POINT triDn[3] = { { fDx - 4.0f, fDy - 2.0f }, { fDx + 4.0f, fDy - 2.0f }, { fDx, fDy + 3.0f } };
		_ctx.FillTriangle(triDn, m_ArrowColor);
	}

} // namespace dxgui

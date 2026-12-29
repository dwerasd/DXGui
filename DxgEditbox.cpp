// DxgEditbox.cpp
#include "DxgEditbox.h"
#include "DxgCaretStop.h"
#include "DxgKeys.h"

#include <cstdio>
#include <cwchar>
#include <cstdlib>
#include <chrono>


namespace
{
	// 캐럿 깜박임(벽시계 1초 주기, 0.5초 켜짐부터): 호스트가 입력 없을 때 프레임을 줄여도 주기가 늘지 않게 시각으로 센다.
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

	std::wstring C_DXG_EDITBOX::DataToString_() const
	{
		if (m_pData == nullptr) { return std::wstring(); }
		wchar_t buf_[64];
		switch (m_DataType)
		{
		case DXG_EDIT_INT32:
			std::swprintf(buf_, 64, L"%d",
				*static_cast<int32_t*>(m_pData));
			return std::wstring(buf_);
		case DXG_EDIT_INT64:
			std::swprintf(buf_, 64, L"%lld",
				static_cast<long long>(*static_cast<int64_t*>(m_pData)));
			return std::wstring(buf_);
		case DXG_EDIT_FLOAT:
			std::swprintf(buf_, 64, L"%g",
				static_cast<double>(*static_cast<float*>(m_pData)));
			return std::wstring(buf_);
		case DXG_EDIT_TEXT:
			return *static_cast<std::wstring*>(m_pData);
		case DXG_EDIT_YMD:
		{
			const int32_t v_ = *static_cast<int32_t*>(m_pData);
			if (v_ <= 0) { return std::wstring(); }
			const int y_ = v_ / 10000;
			const int m_ = (v_ / 100) % 100;
			const int d_ = v_ % 100;
			std::swprintf(buf_, 64, L"%04d-%02d-%02d", y_, m_, d_);
			return std::wstring(buf_);
		}
		}
		return std::wstring();
	}


	void C_DXG_EDITBOX::StringToData_()
	{
		if (m_pData == nullptr) { return; }
		switch (m_DataType)
		{
		case DXG_EDIT_INT32:
			*static_cast<int32_t*>(m_pData) =
				static_cast<int32_t>(std::wcstol(m_sBuffer.c_str(), nullptr, 10));
			break;
		case DXG_EDIT_INT64:
			*static_cast<int64_t*>(m_pData) =
				static_cast<int64_t>(std::wcstoll(m_sBuffer.c_str(), nullptr, 10));
			break;
		case DXG_EDIT_FLOAT:
			*static_cast<float*>(m_pData) =
				static_cast<float>(std::wcstod(m_sBuffer.c_str(), nullptr));
			break;
		case DXG_EDIT_TEXT:
			*static_cast<std::wstring*>(m_pData) = m_sBuffer;
			break;
		case DXG_EDIT_YMD:
		{
			std::wstring digits_;
			for (wchar_t c_ : m_sBuffer)
			{
				if (c_ >= L'0' && c_ <= L'9') { digits_.push_back(c_); }
			}
			if (digits_.size() == 8)
			{
				*static_cast<int32_t*>(m_pData) =
					static_cast<int32_t>(std::wcstol(digits_.c_str(), nullptr, 10));
			}
			// 불완전한 입력은 데이터 변경 안 함 (기존 값 보존).
			break;
		}
		}
	}


	void C_DXG_EDITBOX::Load_()
	{
		m_sBuffer = DataToString_();
		m_sLoaded = m_sBuffer;
		m_bDotStop = false;
		m_Undo.Reset(m_sBuffer);
	}


	void C_DXG_EDITBOX::CommitIfEdited_()
	{
		if (m_sBuffer == m_sLoaded) { return; }
		StringToData_();
		m_sLoaded = m_sBuffer;
	}


	// 숫자만 추출 후 "YYYY-MM-DD" 형식 재구성. 8자리 초과는 잘림.
	void C_DXG_EDITBOX::NormalizeYmdBuffer_()
	{
		std::wstring digits_;
		for (wchar_t c_ : m_sBuffer)
		{
			if (c_ >= L'0' && c_ <= L'9') { digits_.push_back(c_); }
		}
		if (digits_.size() > 8) { digits_.resize(8); }
		std::wstring out_;
		for (size_t i_ = 0; i_ < digits_.size(); ++i_)
		{
			if (i_ == 4 || i_ == 6) { out_.push_back(L'-'); }
			out_.push_back(digits_[i_]);
		}
		m_sBuffer = std::move(out_);
		m_uCaret = m_sBuffer.size();
	}


	void C_DXG_EDITBOX::Render(IDrawContext& _ctx, _DXG_POINT _origin)
	{
		if (!m_bVisible) { return; }

		// 포커스만 있고 고치지 않은 동안 밖에서 바뀐 바인딩 값은 바로 보인다 - 커밋을 건너뛰므로 화면 글과 실제 값이 갈리지 않게.
		if (m_bFocused && m_sBuffer == m_sLoaded && DataToString_() != m_sLoaded)
		{
			const bool bAll_ = (m_uSelAnchor == 0 && m_uCaret == m_sBuffer.size());
			Load_();
			if (bAll_) { m_uCaret = m_sBuffer.size(); }
		}

		const _DXG_RECT abs_ = AbsRect(_origin);
		const bool  bHover_ = _ctx.IsMouseHovered(abs_);
		// 텍스트 정렬 오프셋 — 표시문자열이 박스보다 짧을 때만(넘치면 기존 스크롤). 캐럿/선택/히트가 fTx0_ 경유 동반이동.
		float fAlignOff_ = 0.0f;
		if (m_eTextAlign != DXG_TEXT_ALIGN_LEFT && m_hFont != INVALID_FONT)
		{
			const std::wstring sMeas_ = m_bFocused ? m_sBuffer : DataToString_();
			const float fInnerW_ = abs_.w - 8.0f;
			const float fTextW_  = sMeas_.empty() ? 0.0f : _ctx.MeasureText(m_hFont, sMeas_.c_str(), m_fFontScale).w;
			if (fTextW_ < fInnerW_) { fAlignOff_ = (m_eTextAlign == DXG_TEXT_ALIGN_CENTER) ? (fInnerW_ - fTextW_) * 0.5f : (fInnerW_ - fTextW_); }
		}
		const float fTx0_   = abs_.x + 4.0f + fAlignOff_;	// 텍스트 좌측 기준 X(+정렬 오프셋)
		// YMD 는 마스킹 필드 — 캐럿/드래그 미세편집 대신 append+정규화(캐럿=끝) 단순 모드.
		const bool  bYmd_   = (m_DataType == DXG_EDIT_YMD);

		// 캐럿 인덱스(문자 경계) → 픽셀 X(텍스트 좌측 기준). 부분문자열 측정.
		auto caretX_ = [&](size_t _i) -> float
		{
			if (m_hFont == INVALID_FONT || _i == 0 || m_sBuffer.empty()) { return 0.0f; }
			if (_i > m_sBuffer.size()) { _i = m_sBuffer.size(); }
			return _ctx.MeasureText(m_hFont, m_sBuffer.substr(0, _i).c_str(), m_fFontScale).w;
		};
		// 로컬 X(픽셀, 텍스트 좌측 기준) → 가장 가까운 문자 경계 인덱스.
		auto hitIdx_ = [&](float _localX) -> size_t
		{
			size_t uBest_ = 0;
			float  fBestD_ = (_localX < 0.0f) ? -_localX : _localX;
			for (size_t i_ = 0; i_ < m_sBuffer.size();)
			{
				i_ = nextStop_(m_sBuffer, i_);
				const float fW_ = caretX_(i_);
				const float fD_ = (_localX < fW_) ? (fW_ - _localX) : (_localX - fW_);
				if (fD_ <= fBestD_) { fBestD_ = fD_; uBest_ = i_; }
			}
			return uBest_;
		};

		// ── 입력: 더블클릭(전체선택) / 클릭(캐럿) / 드래그(범위) / 외부클릭(커밋) ──
		if (m_bEnabled && bHover_ && _ctx.IsMouseDoubleClicked(DXG_MOUSE_LEFT))
		{
			if (!m_bFocused) { m_bFocused = true; Load_(); m_nBlinkCnt = 0; }
			m_uSelAnchor = 0; m_uCaret = m_sBuffer.size();	// 전체선택
			m_bDragSel = false;
			m_bDotStop = false;
		}
		else if (_ctx.IsMouseClicked(DXG_MOUSE_LEFT))
		{
			if (bHover_ && m_bEnabled)
			{
				const bool bWasFocused_ = m_bFocused;
				const bool bShiftClick_ = _ctx.IsKeyDown(DXG_VK_SHIFT);
				if (!m_bFocused) { m_bFocused = true; Load_(); m_nBlinkCnt = 0; }
				m_bDotStop = false;
				const size_t uHit_ = bYmd_ ? m_sBuffer.size()
					: hitIdx_(_ctx.GetMousePos().x - fTx0_ + m_fScrollX);
				m_uCaret = uHit_;
				// Shift+클릭(이미 포커스) → 앵커 유지(선택 확장). 그 외엔 앵커=캐럿(선택 해제).
				if (!(bShiftClick_ && bWasFocused_)) { m_uSelAnchor = uHit_; }
				m_bDragSel = !bYmd_;	// YMD 제외 드래그선택 개시
			}
			else if (m_bFocused)	// 박스 밖 클릭 → 커밋 + 포커스 해제
			{
				CommitIfEdited_();
				m_bFocused = false;
				m_bDragSel = false;
			}
		}
		// 드래그 중 — 앵커 고정, 캐럿이 마우스를 따라가며 범위 확장.
		if (m_bDragSel && m_bFocused && _ctx.IsMouseDown(DXG_MOUSE_LEFT))
		{
			m_uCaret = hitIdx_(_ctx.GetMousePos().x - fTx0_ + m_fScrollX);
		}
		if (_ctx.IsMouseReleased(DXG_MOUSE_LEFT)) { m_bDragSel = false; }

		// 캐럿/앵커 클램프 후 선택범위 산출.
		if (m_uCaret > m_sBuffer.size())     { m_uCaret = m_sBuffer.size(); }
		if (m_uSelAnchor > m_sBuffer.size()) { m_uSelAnchor = m_sBuffer.size(); }
		m_uCaret = snapStop_(m_sBuffer, m_uCaret);
		m_uSelAnchor = snapStop_(m_sBuffer, m_uSelAnchor);
		const size_t uSelL_ = (m_uSelAnchor < m_uCaret) ? m_uSelAnchor : m_uCaret;
		const size_t uSelR_ = (m_uSelAnchor < m_uCaret) ? m_uCaret : m_uSelAnchor;
		const bool   bHasSel_ = (uSelL_ != uSelR_);

		// ── 가로 스크롤(ES_AUTOHSCROLL 등가) — 캐럿이 보이도록 텍스트를 좌우로 민다 ──
		const float fInnerW_ = (abs_.w > 8.0f) ? (abs_.w - 8.0f) : 0.0f;
		if (!m_bFocused) { m_fScrollX = 0.0f; }	// 비포커스 = 좌측부터 표시
		else if (m_hFont != INVALID_FONT)
		{
			const float fCaretPix_ = caretX_(m_uCaret);
			if (fCaretPix_ - m_fScrollX > fInnerW_) { m_fScrollX = fCaretPix_ - fInnerW_; }	// 캐럿 우측 이탈 → 좌로 스크롤
			if (fCaretPix_ - m_fScrollX < 0.0f)     { m_fScrollX = fCaretPix_; }				// 캐럿 좌측 이탈 → 우로 스크롤
			const float fTotalW_ = caretX_(m_sBuffer.size());
			if (fTotalW_ - m_fScrollX < fInnerW_)   { m_fScrollX = (fTotalW_ > fInnerW_) ? (fTotalW_ - fInnerW_) : 0.0f; }	// 끝 공백 방지
			if (m_fScrollX < 0.0f) { m_fScrollX = 0.0f; }
		}

		// ── 렌더: 배경/테두리/[선택]/텍스트/[조합]/캐럿 ──
		_ctx.FillRect(abs_, m_bEnabled ? m_BgColor : _DXG_COLOR(0xFFEDEFF2u));	// 비활성=회색 배경
		_ctx.DrawRectOutline(abs_,
			m_bFocused ? m_BorderFocusColor : m_BorderColor,
			m_bFocused ? 2.0f : 1.0f);

		const std::wstring sShow_ = m_bFocused ? m_sBuffer : DataToString_();
		const float fFontH_ = _ctx.GetFontHeight(m_hFont, m_fFontScale);
		const float fTextY_ = abs_.y + (abs_.h - fFontH_) * 0.5f;

		_ctx.PushClipRect(abs_);

		// 선택 하이라이트(텍스트 뒤).
		if (m_bFocused && bHasSel_ && m_hFont != INVALID_FONT)
		{
			const float fXL_ = caretX_(uSelL_);
			const float fXR_ = caretX_(uSelR_);
			_ctx.FillRect(_DXG_RECT(fTx0_ + fXL_ - m_fScrollX, fTextY_, fXR_ - fXL_, fFontH_),
				_DXG_COLOR(0xFFB5D2FFu));
		}
		// 텍스트.
		if (!sShow_.empty() && m_hFont != INVALID_FONT)
		{
			_ctx.DrawText(m_hFont, _DXG_POINT(fTx0_ - m_fScrollX, fTextY_), sShow_.c_str(), m_bEnabled ? m_TextColor : _DXG_COLOR(0xFFAAB2BEu), m_fFontScale);	// 비활성=회색 텍스트
		}
		// IME 조합중(미확정) — 캐럿 위치에 밑줄로 표기. 확정은 PollTextInput 으로 들어옴.
		float fCompW_ = 0.0f;
		if (m_bFocused && m_hFont != INVALID_FONT)
		{
			const wchar_t* pComp_ = _ctx.PollComposition();
			if (pComp_ != nullptr && pComp_[0] != L'\0')
			{
				fCompW_ = _ctx.MeasureText(m_hFont, pComp_, m_fFontScale).w;
				const float fCx_ = fTx0_ + caretX_(m_uCaret) - m_fScrollX;
				_ctx.DrawText(m_hFont, _DXG_POINT(fCx_, fTextY_), pComp_, m_BorderFocusColor, m_fFontScale);
				_ctx.DrawLine(_DXG_POINT(fCx_, fTextY_ + fFontH_ - 1.0f),
					_DXG_POINT(fCx_ + fCompW_, fTextY_ + fFontH_ - 1.0f), m_BorderFocusColor, 1.0f);
			}
		}
		// 캐럿 blink - 선택범위가 없을 때만(선택 중엔 하이라이트로 대체). 벽시계 주기(caret_on_), 포커스 때 m_nBlinkCnt=0 으로 켜짐부터 다시 시작.
		if (m_bFocused)
		{
			if (caret_on_(&m_nBlinkCnt) && !bHasSel_)
			{
				const float fCaretX_ = fTx0_ + caretX_(m_uCaret) - m_fScrollX + fCompW_;
				_ctx.FillRect(_DXG_RECT(fCaretX_, fTextY_, 2.0f, fFontH_), m_BorderFocusColor);
			}
		}

		_ctx.PopClipRect();

		// ── 키 입력 처리(포커스 시) ──
		if (m_bFocused && m_bEnabled)
		{
			const bool bCtrl_  = _ctx.IsKeyDown(DXG_VK_CONTROL);
			const bool bShift_ = _ctx.IsKeyDown(DXG_VK_SHIFT);
			m_Undo.Begin(m_sBuffer, m_uCaret);
			const bool bErase_ = _ctx.IsKeyPressed(DXG_VK_BACK) || _ctx.IsKeyPressed(DXG_VK_DELETE);
			const bool bText_ = _ctx.PollTextInput() != nullptr;
			const E_DXG_EDIT_OP eOp_ = (bHasSel_ || bCtrl_ || bErase_ == bText_) ? E_DXG_EDIT_OP::OTHER : (bText_ ? E_DXG_EDIT_OP::TYPE : E_DXG_EDIT_OP::ERASE);

			// 정수 칸의 소수부 버리기는 다른 편집·이동 키나 선택 교체가 오면 끝난다.
			if (bHasSel_ || (bCtrl_ && _ctx.IsKeyPressed('V'))
				|| _ctx.IsKeyPressed(DXG_VK_BACK) || _ctx.IsKeyPressed(DXG_VK_DELETE)
				|| _ctx.IsKeyPressed(DXG_VK_LEFT) || _ctx.IsKeyPressed(DXG_VK_RIGHT)
				|| _ctx.IsKeyPressed(DXG_VK_HOME) || _ctx.IsKeyPressed(DXG_VK_END)) { m_bDotStop = false; }

			// 클립보드 — Ctrl+C(복사)/X(잘라내기)/V(붙여넣기). Ctrl 조합 문자는 WM_CHAR(<0x20)
			// 가 호스트에서 걸러지므로 텍스트입력 경로와 충돌 없음.
			if (bCtrl_ && _ctx.IsKeyPressed('C') && bHasSel_)
			{
				_ctx.SetClipboardText(m_sBuffer.substr(uSelL_, uSelR_ - uSelL_).c_str());
			}
			if (bCtrl_ && _ctx.IsKeyPressed('X') && bHasSel_)
			{
				if (_ctx.TrySetClipboardText(m_sBuffer.substr(uSelL_, uSelR_ - uSelL_).c_str()))	// 복사에 실패하면 글을 남긴다
				{
					m_sBuffer.erase(uSelL_, uSelR_ - uSelL_);
					m_uCaret = uSelL_; m_uSelAnchor = uSelL_;
				}
			}
			if (bCtrl_ && _ctx.IsKeyPressed('V'))
			{
				const wchar_t* pClip_ = _ctx.GetClipboardText();
				if (pClip_ != nullptr)
				{
					if (uSelL_ != uSelR_)	// 선택범위 교체(붙여넣기 직전 상태 기준)
					{
						m_sBuffer.erase(uSelL_, uSelR_ - uSelL_);
						m_uCaret = uSelL_; m_uSelAnchor = uSelL_;
					}
					// 개행/탭 제외 + 타입 필터로 캐럿 위치 삽입.
					for (const wchar_t c_ : std::wstring(pClip_))
					{
						if (c_ == L'\r' || c_ == L'\n' || c_ == L'\t') { continue; }
						if (c_ == L'.' && (m_DataType == DXG_EDIT_INT32 || m_DataType == DXG_EDIT_INT64)) { break; }	// 정수 칸 - 소수부를 이어 붙이면 72000.0 이 720000 이 된다
						bool bOk_;
						if (bYmd_) { bOk_ = false; }	// YMD 는 붙여넣기 미지원(마스킹)
						else if (m_DataType == DXG_EDIT_TEXT) { bOk_ = (m_sBuffer.size() < m_uTextMax); }
						else
						{
							const bool bDigit_ = (c_ >= L'0' && c_ <= L'9');
							const bool bSign_  = (c_ == L'-' && m_uCaret == 0
								&& m_sBuffer.find(L'-') == std::wstring::npos);
							const bool bDot_   = (c_ == L'.' && m_DataType == DXG_EDIT_FLOAT
								&& m_sBuffer.find(L'.') == std::wstring::npos);
							bOk_ = bDigit_ || bSign_ || bDot_;
						}
						if (bOk_) { m_sBuffer.insert(m_uCaret, 1, c_); ++m_uCaret; }
					}
					m_uSelAnchor = m_uCaret;
				}
			}

			// 백스페이스.
			if (_ctx.IsKeyPressed(DXG_VK_BACK))
			{
				if (bHasSel_)	// 선택범위 → 통째 삭제
				{
					m_sBuffer.erase(uSelL_, uSelR_ - uSelL_);
					m_uCaret = uSelL_; m_uSelAnchor = uSelL_;
				}
				else if (bYmd_ && !m_sBuffer.empty())
				{
					// 숫자 한 자리 후퇴. dash 가 마지막이면 dash + 그 앞 숫자 함께 제거.
					m_sBuffer.pop_back();
					if (!m_sBuffer.empty() && m_sBuffer.back() == L'-') { m_sBuffer.pop_back(); }
					NormalizeYmdBuffer_();
					m_uCaret = m_sBuffer.size(); m_uSelAnchor = m_uCaret;
				}
				else if (m_uCaret > 0)
				{
					const size_t uFrom_ = prevStop_(m_sBuffer, m_uCaret);	// 캐럿 앞 한 글자(서로게이트 쌍은 쌍째)
					m_sBuffer.erase(uFrom_, m_uCaret - uFrom_);
					m_uCaret = uFrom_; m_uSelAnchor = uFrom_;
				}
			}
			// Delete — 캐럿 뒤 1자(또는 선택범위). YMD 제외.
			if (_ctx.IsKeyPressed(DXG_VK_DELETE) && !bYmd_)
			{
				if (bHasSel_)
				{
					m_sBuffer.erase(uSelL_, uSelR_ - uSelL_);
					m_uCaret = uSelL_; m_uSelAnchor = uSelL_;
				}
				else if (m_uCaret < m_sBuffer.size())
				{
					m_sBuffer.erase(m_uCaret, nextStop_(m_sBuffer, m_uCaret) - m_uCaret);
				}
			}
			// 텍스트 입력 큐 흡수(IME 결과 포함) — 선택범위가 있으면 교체 후 캐럿 삽입.
			const wchar_t* pTxt_ = _ctx.PollTextInput();
			if (pTxt_ != nullptr)
			{
				if (bHasSel_)
				{
					m_sBuffer.erase(uSelL_, uSelR_ - uSelL_);
					m_uCaret = uSelL_; m_uSelAnchor = uSelL_;
				}
				const std::wstring sNew_(pTxt_);
				if (bYmd_)
				{
					// 숫자만 받음 + dash 무시(정규화가 자동 삽입). 캐럿=끝.
					for (wchar_t c_ : sNew_)
					{
						if (c_ >= L'0' && c_ <= L'9') { m_sBuffer.push_back(c_); }
					}
					NormalizeYmdBuffer_();
					m_uCaret = m_sBuffer.size(); m_uSelAnchor = m_uCaret;
				}
				else
				{
					for (wchar_t c_ : sNew_)
					{
						if (c_ == L'.' && (m_DataType == DXG_EDIT_INT32 || m_DataType == DXG_EDIT_INT64)) { m_bDotStop = true; }
						if (m_bDotStop) { break; }	// 정수 칸의 소수부 - 다음 프레임에 이어 친 것까지 버린다
						bool bOk_;
						if (m_DataType == DXG_EDIT_TEXT)
						{
							bOk_ = (m_sBuffer.size() < m_uTextMax);
						}
						else
						{
							// 숫자 모드 — 숫자/부호/소수점만. 부호는 맨앞, 소수점은 FLOAT+미존재.
							const bool bDigit_ = (c_ >= L'0' && c_ <= L'9');
							const bool bSign_  = (c_ == L'-' && m_uCaret == 0
								&& m_sBuffer.find(L'-') == std::wstring::npos);
							const bool bDot_   = (c_ == L'.' && m_DataType == DXG_EDIT_FLOAT
								&& m_sBuffer.find(L'.') == std::wstring::npos);
							bOk_ = bDigit_ || bSign_ || bDot_;
						}
						if (bOk_)
						{
							m_sBuffer.insert(m_uCaret, 1, c_);
							++m_uCaret;
						}
					}
					m_uSelAnchor = m_uCaret;
				}
			}
			m_Undo.End(m_sBuffer, m_uCaret, eOp_);

			// 전체 선택 / 되돌리기 / 다시 하기. 같은 프레임에 확정된 한글이 선택을 덮어쓰지 않게 글자 입력 뒤에 한다
			if (bCtrl_ && _ctx.IsKeyPressed('A')) { m_uSelAnchor = 0; m_uCaret = m_sBuffer.size(); }
			if (bCtrl_ && (_ctx.IsKeyPressed('Z') ? m_Undo.Undo(&m_sBuffer, &m_uCaret) : (_ctx.IsKeyPressed('Y') && m_Undo.Redo(&m_sBuffer, &m_uCaret))))
			{
				m_uSelAnchor = m_uCaret;
				m_bDotStop = false;
			}
			// 좌우 화살표 / Home / End — 캐럿 이동. Shift 동반 시 앵커 유지(선택 확장). YMD 제외.
			if (!bYmd_)
			{
				if (_ctx.IsKeyPressed(DXG_VK_LEFT)  && m_uCaret > 0)               { m_uCaret = prevStop_(m_sBuffer, m_uCaret); if (!bShift_) { m_uSelAnchor = m_uCaret; } }
				if (_ctx.IsKeyPressed(DXG_VK_RIGHT) && m_uCaret < m_sBuffer.size()) { m_uCaret = nextStop_(m_sBuffer, m_uCaret); if (!bShift_) { m_uSelAnchor = m_uCaret; } }
				if (_ctx.IsKeyPressed(DXG_VK_HOME))  { m_uCaret = 0; if (!bShift_) { m_uSelAnchor = 0; } }
				if (_ctx.IsKeyPressed(DXG_VK_END))   { m_uCaret = m_sBuffer.size(); if (!bShift_) { m_uSelAnchor = m_uCaret; } }
			}
			// 엔터 → 커밋 + 포커스 해제. (Tab 은 매니저가 포커스 순회로 소유)
			if (_ctx.IsKeyPressed(DXG_VK_RETURN))
			{
				CommitIfEdited_();
				m_bFocused = false;
				if (m_OnEnter) { m_OnEnter(); }	// 커밋 후 확정 콜백(종목적용 등)
			}
		}
	}

	// 포커스 순회(Tab) 진입/이탈 — 매니저가 호출. 진입=버퍼 적재+전체선택, 이탈=커밋.
	void C_DXG_EDITBOX::SetFocused(bool _b)
	{
		if (_b)
		{
			if (!m_bFocused) { m_bFocused = true; Load_(); m_nBlinkCnt = 0; }
			m_uSelAnchor = 0; m_uCaret = m_sBuffer.size();	// Tab 진입 = 전체선택(관례)
			m_bDragSel = false;
		}
		else if (m_bFocused)
		{
			CommitIfEdited_();
			m_bFocused = false;
			m_bDragSel = false;
		}
	}

} // namespace dxgui

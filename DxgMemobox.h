// DxgMemobox.h: 여러 줄 메모 칸 위젯(WU 15).
// 묶인 std::wstring 에 바로 쓴다(포커스 이탈 커밋 없음). Enter = 줄바꿈 '\n'. 길이 상한 = UTF-16 단위(서로게이트 쌍을 자르지 않는다).
// 높이는 고정, 줄이 넘치면 칸 안에서 세로 스크롤한다(캐럿 따라가기 + 휠). 한글 입력 = 호스트 IME 브리지(SetImeTarget) + PollComposition 인라인 표시.
// 한 줄 편집칸(C_DXG_EDITBOX)과 별개 클래스 - 편집칸의 크기·동작은 바뀌지 않는다.
#pragma once

#include "DxgWidget.h"
#include "DxgDrawContext.h"
#include "DxgTheme.h"
#include "DxgTextUndo.h"

#include <string>
#include <vector>
#include <unordered_map>


namespace dxgui
{
	class C_DXG_MEMOBOX : public C_DXG_WIDGET
	{
	private:
		struct _LINE { size_t m_uBeg; size_t m_uEnd; };	// 보이는 줄 하나 = 텍스트 [m_uBeg, m_uEnd) ('\n' 은 m_uEnd 에 포함하지 않는다)
		std::wstring* m_pText;			// 바인딩(쓰기 직결). nullptr 이면 그리기만 하고 입력은 무시
		size_t        m_uMax;			// 상한(UTF-16 단위, NUL 제외)
		FontHandle    m_hFont;
		_DXG_COLOR    m_TextColor;
		_DXG_COLOR    m_BgColor;
		_DXG_COLOR    m_BorderColor;
		_DXG_COLOR    m_BorderFocusColor;
		_DXG_COLOR    m_HintColor;		// 빈 칸 안내 글자색
		std::wstring  m_sHint;			// 빈 칸 안내(포커스 없고 비었을 때만)
		bool          m_bFocused;
		size_t        m_uCaret;			// 캐럿(텍스트 인덱스, 선택 끝점)
		size_t        m_uSelAnchor;		// 선택 앵커(== m_uCaret 이면 선택 없음)
		bool          m_bDragSel;
		int           m_nBlinkCnt;
		float         m_fScrollY;		// 칸 안 세로 스크롤(px, 0 = 맨 위)
		float         m_fPrefX;			// 위·아래 이동 때 기억하는 x(px, 음수 = 없음)
		bool          m_bCaretToView;	// 다음 렌더에서 캐럿이 보이게 스크롤
		// 줄 배치 캐시 - 텍스트·폭·글꼴·배율이 바뀔 때만 다시 계산
		std::vector<_LINE> m_vLines;
		std::wstring  m_sLayoutText;
		float         m_fLayoutW;
		FontHandle    m_hLayoutFont;
		float         m_fLayoutScale;
		float         m_fLineH;
		std::unordered_map<wchar_t, float> m_mCharW;	// 글자 폭 캐시(글꼴·배율이 바뀌면 비운다)
		C_DXG_TEXT_UNDO m_Undo;
	public:
		C_DXG_MEMOBOX();
		~C_DXG_MEMOBOX() override = default;

		void BindText(std::wstring* _pText, size_t _uMaxUnits);
		void SetFont(FontHandle _h) { m_hFont = _h; }
		void SetColors(_DXG_COLOR _bg, _DXG_COLOR _border, _DXG_COLOR _borderFocus, _DXG_COLOR _text)
		{ m_BgColor = _bg; m_BorderColor = _border; m_BorderFocusColor = _borderFocus; m_TextColor = _text; }
		void SetHint(const std::wstring& _s) { m_sHint = _s; }
		void ClearUndo() { m_Undo.Reset((m_pText != nullptr) ? *m_pText : std::wstring()); }	// 묶인 글이 다른 대상의 글로 바뀌었다
		size_t MaxUnits() const { return m_uMax; }
		// 줄이 칸 높이를 넘는가 - 스크롤 창 호스트가 휠을 이 칸에 넘길지 정할 때 쓴다(wheelToWidget_)
		bool CanScroll() const;

		E_DXG_WIDGET_TYPE GetType() const override     { return DXG_WIDGET_MEMOBOX; }
		const char*       GetTypeName() const override { return "memobox"; }
		bool AcceptsFocus() const override { return true; }
		bool IsFocused() const override    { return m_bFocused; }
		void SetFocused(bool _b) override;	// 진입 = 캐럿을 끝으로(전체 선택 안 함), 이탈 = 선택 해제
		void Render(IDrawContext& _ctx, _DXG_POINT _origin) override;
	private:
		void relayout_(IDrawContext& _ctx, float _fTextW);
		float charW_(IDrawContext& _ctx, wchar_t _ch);
		size_t lineOf_(size_t _uIdx) const;
		size_t hitTest_(IDrawContext& _ctx, float _fX, float _fY) const;	// 칸 안쪽 좌표 -> 텍스트 인덱스
		void insert_(const std::wstring& _s);	// 선택 대체 + 정규화 + 상한 절단(서로게이트 보존) + 캐럿 이동
		void eraseSel_();
	};
} // namespace dxgui

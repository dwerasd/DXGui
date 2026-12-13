// DxgListGrid.cpp
#include "DxgListGrid.h"
#include "DxgKeys.h"		// DXG_VK_CONTROL / DXG_VK_SHIFT(다중 선택)

#include <cmath>
#include <algorithm>
#include <chrono>
#include <cwchar>


namespace dxgui
{
	namespace
	{
		// 컨텍스트(호스트 창)별 키보드 포커스 소유 격자 - 키를 받는 격자는 컨텍스트당 하나.
		// CEILING: 컨텍스트 수만큼 선형 탐색(창 수십 개 이하 전제). 컨텍스트는 만든 UI 스레드에서만 그리므로 스레드마다 따로 둔다.
		struct _KEY_OWNER_SLOT
		{
			const IDrawContext*   pCtx;
			const C_DXG_LISTGRID* pOwner;
			bool                  bSeen;	// 이번 프레임에 소유자가 보이는 채로 그려졌는가
		};

		// 스레드 종료·정적 소멸 순서와 무관하게 격자 소멸자가 접근할 수 있도록 목록은 해제하지 않는다(스레드당 포인터 하나).
		std::vector<_KEY_OWNER_SLOT>& keySlots_()
		{
			thread_local std::vector<_KEY_OWNER_SLOT>* pSlots_ = nullptr;
			if (pSlots_ == nullptr) { pSlots_ = new std::vector<_KEY_OWNER_SLOT>(); }
			return *pSlots_;
		}

		_KEY_OWNER_SLOT* findKeySlot_(const IDrawContext* _pCtx, bool _bCreate)
		{
			std::vector<_KEY_OWNER_SLOT>& v_ = keySlots_();
			for (_KEY_OWNER_SLOT& s_ : v_) { if (s_.pCtx == _pCtx) { return &s_; } }
			if (!_bCreate) { return nullptr; }
			v_.push_back(_KEY_OWNER_SLOT{ _pCtx, nullptr, false });
			return &v_.back();
		}

		uint64_t nowMs_()
		{
			return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now().time_since_epoch()).count());
		}

		// 셀 비교 - 숫자 셀은 항상 비숫자 셀보다 앞, 숫자끼리는 수치, 비숫자끼리는 문자열(wcscmp). 음수=a<b.
		// 수치와 문자열 비교를 섞으면 엄격한 약순서가 깨져(예: "-3" < "+5" < "," < "-3") std::stable_sort 가 미정의 동작이 된다.
		// NaN·무한대(wcstod 가 받는 "nan"/"inf"/"1e999")는 숫자로 보지 않는다.
		// 천단위 쉼표와 끝의 '%' 하나는 무시한다("12,345", "+3.20%" 도 수치 비교).
		int cellCompare_(const std::wstring& _a, const std::wstring& _b)
		{
			const auto parseNum = [](const std::wstring& _s, double& _out) -> bool
			{
				if (_s.empty() || _s.size() >= 64) { return false; }
				wchar_t buf_[64]{};
				size_t n_ = 0;
				for (const wchar_t c_ : _s) { if (c_ != L',') { buf_[n_++] = c_; } }
				if (n_ > 0 && buf_[n_ - 1] == L'%') { buf_[--n_] = L'\0'; }
				if (n_ == 0) { return false; }
				wchar_t* pEnd = nullptr;
				_out = ::wcstod(buf_, &pEnd);
				return (pEnd != nullptr) && (pEnd != buf_) && (*pEnd == L'\0') && std::isfinite(_out);	// 전체가 유한한 숫자여야
			};
			double va = 0.0, vb = 0.0;
			const bool na = parseNum(_a, va);
			const bool nb = parseNum(_b, vb);
			if (na && nb) { return (va < vb) ? -1 : (va > vb) ? 1 : 0; }
			if (na != nb) { return na ? -1 : 1; }
			return ::wcscmp(_a.c_str(), _b.c_str());
		}

		// 값 없음 표시(빈 칸, 공백뿐인 칸, "-" 하나) - 정렬 방향과 무관하게 항상 맨 아래로 보낸다.
		bool isSinkCell_(const std::wstring& _s)
		{
			size_t b_ = 0, e_ = _s.size();
			while (b_ < e_ && _s[b_] == L' ') { ++b_; }
			while (e_ > b_ && _s[e_ - 1] == L' ') { --e_; }
			return (b_ == e_) || ((e_ - b_ == 1) && _s[b_] == L'-');
		}

		// 정렬 순서 - 값 없음 칸은 방향과 무관하게 맨 뒤(서로는 동치), 나머지는 cellCompare_ 에 방향만 적용. 엄격한 약순서.
		bool cellLess_(const std::wstring& _a, const std::wstring& _b, bool _bAsc)
		{
			const bool sa = isSinkCell_(_a);
			const bool sb = isSinkCell_(_b);
			if (sa || sb) { return !sa && sb; }
			const int cmp = cellCompare_(_a, _b);
			return _bAsc ? (cmp < 0) : (cmp > 0);
		}
	}

	void C_DXG_LISTGRID::sortRows_()
	{
		const int nCols = static_cast<int>(m_vCols.size());
		if (m_nSortCol < 0 || m_nSortCol >= nCols) { return; }
		const int  col = m_nSortCol;
		const bool asc = m_bSortAsc;
		static const std::wstring kEmpty;
		std::stable_sort(m_vRows.begin(), m_vRows.end(),
			[col, asc](const std::vector<_DXG_GRID_CELL>& _a, const std::vector<_DXG_GRID_CELL>& _b) -> bool
			{
				const std::wstring& sa = (col < static_cast<int>(_a.size())) ? _a[col].sText : kEmpty;
				const std::wstring& sb = (col < static_cast<int>(_b.size())) ? _b[col].sText : kEmpty;
				return cellLess_(sa, sb, asc);
			});
	}

	void C_DXG_LISTGRID::SortBy(int _nCol, bool _bAsc)
	{
		if (_nCol < 0 || _nCol >= static_cast<int>(m_vCols.size())) { return; }
		m_nSortCol = _nCol;
		m_bSortAsc = _bAsc;
		this->sortRows_();
		m_nSelRow = -1;
		std::fill(m_vMark.begin(), m_vMark.end(), static_cast<uint8_t>(0));	// 정렬로 행이 바뀌었다
		m_nAnchor = -1;
	}

	void C_DXG_LISTGRID::HeaderSortClick(int _nCol)
	{
		if (_nCol < 0 || _nCol >= static_cast<int>(m_vCols.size())) { return; }
		if (m_nSortCol == _nCol)
		{
			if (m_bSortAsc) { m_bSortAsc = false; this->sortRows_(); }
			else if (m_bSortClear) { m_nSortCol = -1; m_bSortAsc = true; }	// 정렬 해제 - 행은 다시 정렬하지 않는다(호출처가 자기 순서로 채운다)
			else { m_bSortAsc = true; this->sortRows_(); }
		}
		else { m_nSortCol = _nCol; m_bSortAsc = true; this->sortRows_(); }
		m_nSelRow = -1;
		std::fill(m_vMark.begin(), m_vMark.end(), static_cast<uint8_t>(0));	// 정렬로 행이 바뀌었다
		m_nAnchor = -1;
	}

	// 보통 좌클릭 행 선택 -다중 선택이면 표시를 그 행 하나로, 선택이 바뀔 때만 OnSelect, OnClick 은 매번.
	void C_DXG_LISTGRID::pickRow_(int _r)
	{
		if (_r < 0 || _r >= static_cast<int>(m_vRows.size())) { return; }
		if (m_vMark.size() != m_vRows.size()) { m_vMark.assign(m_vRows.size(), 0); }
		// 보류 중이던 방향키 이동이 있으면 호출처가 아는 선택은 보류 시작 때의 행이다 - 클릭이 그 보류를 대신한다
		const int nPrev_ = m_Settle.bPending ? m_nPendBase : m_nSelRow;
		m_Settle.Cancel();
		if (m_bMulti)
		{
			std::fill(m_vMark.begin(), m_vMark.end(), static_cast<uint8_t>(0));
			m_vMark[_r] = 1;
			m_nAnchor = _r;
		}
		m_nSelRow = _r;
		if (nPrev_ != _r && m_OnSelect) { m_OnSelect(_r); }
		if (m_OnClick) { m_OnClick(_r); }
	}

	// 위/아래 방향키 행 이동. 다중 선택이면 표시가 선택 행 하나(또는 없음)뿐일 때는 클릭처럼 표시가 따라가고,
	// Ctrl/Shift 로 만든 표시 집합은 지우지 않고 선택 행만 옮긴다(삭제 대상 표시 보존).
	void C_DXG_LISTGRID::keyMove_(int _nTo)
	{
		if (_nTo < 0 || _nTo >= static_cast<int>(m_vRows.size())) { return; }
		if (m_vMark.size() != m_vRows.size()) { m_vMark.assign(m_vRows.size(), 0); }
		const int nFrom_ = m_nSelRow;
		if (m_bMulti)
		{
			int nMarked_ = 0;
			for (const uint8_t u_ : m_vMark) { nMarked_ += (u_ != 0) ? 1 : 0; }
			const bool bFollow_ = (nMarked_ == 0) || (nMarked_ == 1 && this->IsRowMarked(nFrom_));
			if (bFollow_)
			{
				std::fill(m_vMark.begin(), m_vMark.end(), static_cast<uint8_t>(0));
				m_vMark[_nTo] = 1;
			}
			m_nAnchor = _nTo;
		}
		m_nSelRow = _nTo;
		if (m_nKeySettleMs == 0)
		{
			if (nFrom_ != _nTo && m_OnSelect) { m_OnSelect(_nTo); }
			if (m_OnClick) { m_OnClick(_nTo); }
			return;
		}
		if (!m_Settle.bPending) { m_nPendBase = nFrom_; }
		m_Settle.OnMove(nowMs_());
	}

	void C_DXG_LISTGRID::flushKeyPick_()
	{
		const int nSel_ = m_nSelRow;
		if (nSel_ < 0 || nSel_ >= static_cast<int>(m_vRows.size())) { return; }
		if (nSel_ != m_nPendBase && m_OnSelect) { m_OnSelect(nSel_); }
		if (m_OnClick) { m_OnClick(nSel_); }
	}

	void C_DXG_LISTGRID::setKeyFocus_(IDrawContext& _ctx, bool _bFocus)
	{
		m_bKeyFocus = _bFocus;
		if (_bFocus)
		{
			_KEY_OWNER_SLOT* pSlot_ = findKeySlot_(&_ctx, true);
			pSlot_->pOwner = this;
			pSlot_->bSeen = true;
		}
		else
		{
			_KEY_OWNER_SLOT* pSlot_ = findKeySlot_(&_ctx, false);
			if (pSlot_ != nullptr && pSlot_->pOwner == this) { pSlot_->pOwner = nullptr; }
		}
	}

	void C_DXG_LISTGRID::EndKeyFrame(const IDrawContext& _ctx)
	{
		_KEY_OWNER_SLOT* pSlot_ = findKeySlot_(&_ctx, false);
		if (pSlot_ == nullptr) { return; }
		if (pSlot_->pOwner != nullptr && !pSlot_->bSeen) { pSlot_->pOwner = nullptr; }
		pSlot_->bSeen = false;
	}

	C_DXG_LISTGRID::~C_DXG_LISTGRID()
	{
		for (_KEY_OWNER_SLOT& s_ : keySlots_()) { if (s_.pOwner == this) { s_.pOwner = nullptr; } }
	}

	C_DXG_LISTGRID::C_DXG_LISTGRID()
		: m_hFont(INVALID_FONT)
		, m_fRowH(22.0f)
		, m_fHeaderH(26.0f)
		, m_nSelRow(-1)
		, m_bRowAlt(true)
		, m_bGridLines(true)
		, m_fScrollbarW(14.0f)
		, m_fCellPad(6.0f)
		, m_HeaderBg(0xFFEDF1F6u)
		, m_HeaderText(0xFF333A44u)
		, m_GridLine(0xFFC4CCD6u)	// 행/열 구분선(가독 위해 진한 회색)
		, m_RowBg(0xFFFFFFFFu)
		, m_RowAltBg(0xFFF4F7FBu)
		, m_SelBg(0xFFD6E4FFu)
		, m_SelText(0xFF1A2638u)
	{
		m_ScrollH.SetOrient(DXG_ORIENT_HORIZ);
	}

	void C_DXG_LISTGRID::drawCellText_(IDrawContext& _ctx, const std::wstring& _s, _DXG_COLOR _color,
		float _colX, float _colW, float _top, float _h, E_DXG_TEXT_ALIGN _align)
	{
		if (_s.empty() || m_hFont == INVALID_FONT || _colW <= 0.0f) { return; }
		_ctx.PushClipRect(_DXG_RECT(_colX, _top, _colW, _h));
		const _DXG_SIZE sz_ = _ctx.MeasureText(m_hFont, _s.c_str(), m_fFontScale);
		float fTx = _colX + m_fCellPad;
		if (_align == DXG_TEXT_ALIGN_CENTER)     { fTx = _colX + (_colW - sz_.w) * 0.5f; }
		else if (_align == DXG_TEXT_ALIGN_RIGHT) { fTx = _colX + _colW - sz_.w - m_fCellPad; }
		const float fTy = _top + (_h - sz_.h) * 0.5f;
		_ctx.DrawText(m_hFont, _DXG_POINT(fTx, fTy), _s.c_str(), _color, m_fFontScale);
		_ctx.PopClipRect();
	}

	// 컬럼 유효폭 - stretch 모드면 마지막 컬럼은 남은 본문폭(나머지 합 제외)을 채운다(윈도우 ListView 식).
	float C_DXG_LISTGRID::effColW_(int _c, float _fBodyW) const
	{
		const int nLast = static_cast<int>(m_vCols.size()) - 1;
		if (!m_bStretchLast || _c != nLast || nLast < 0) { return m_vCols[_c].fWidth; }
		float fOther = 0.0f;
		for (int i = 0; i < nLast; ++i) { fOther += m_vCols[i].fWidth; }
		const float w = _fBodyW - fOther;
		return (w < m_fMinColW) ? m_fMinColW : w;
	}

	void C_DXG_LISTGRID::Render(IDrawContext& _ctx, _DXG_POINT _origin)
	{
		if (!m_bVisible) { return; }

		const _DXG_RECT abs_ = AbsRect(_origin);
		if (abs_.w <= 0.0f || abs_.h <= 0.0f) { return; }

		const int   nRows    = static_cast<int>(m_vRows.size());
		const int   nCols    = static_cast<int>(m_vCols.size());
		const float fHeaderH = m_fHeaderH;
		const float fBodyTop = abs_.y + fHeaderH;
		const float fBodyH   = abs_.h - fHeaderH;
		const float fContentH = static_cast<float>(nRows) * m_fRowH;
		const float fTotalColW = this->totalColW_();

		// 스크롤 필요 판정(가로/세로 상호 의존 - 2회 수렴) + 본문 영역 산출.
		bool bV = fContentH > fBodyH + 0.5f;
		bool bH = !m_bStretchLast && fTotalColW > (abs_.w - (bV ? m_fScrollbarW : 0.0f)) + 0.5f;
		bV = fContentH > (fBodyH - (bH ? m_fScrollbarW : 0.0f)) + 0.5f;
		bH = !m_bStretchLast && fTotalColW > (abs_.w - (bV ? m_fScrollbarW : 0.0f)) + 0.5f;
		const float fBodyW    = abs_.w - (bV ? m_fScrollbarW : 0.0f);
		const float fBodyVisH = fBodyH - (bH ? m_fScrollbarW : 0.0f);
		const _DXG_RECT bodyAbs_(abs_.x, fBodyTop, fBodyW, (fBodyVisH > 0.0f) ? fBodyVisH : 0.0f);

		m_ScrollV.SetMetrics(fContentH, (fBodyVisH > 0.0f) ? fBodyVisH : 0.0f);
		m_ScrollH.SetMetrics(fTotalColW, fBodyW);

		// 키보드 포커스 - 격자 안 좌클릭으로 얻고, 격자 밖 좌클릭(편집 칸·콤보 등 다른 위젯 포함)이나 Tab 으로 잃는다.
		// 편집 칸이 포커스를 가진 동안은 그 칸을 누른 좌클릭이 격자 밖 클릭이라 여기서 이미 풀려 있다.
		// 키를 받는 격자는 컨텍스트당 하나 - 다른 격자가 포커스를 가져갔거나(소유자 아님) 숨겨져 그려지지 않은 동안 소유자 자리를
		// 매니저가 풀었으면(EndKeyFrame) 낡은 포커스는 여기서 버린다. 포커스를 가진 채 그려진 프레임은 소유자 생존으로 기록한다.
		if (!m_bEnabled || _ctx.IsKeyPressed(DXG_VK_TAB)) { this->setKeyFocus_(_ctx, false); }
		else if (_ctx.IsMouseClicked(DXG_MOUSE_LEFT)) { this->setKeyFocus_(_ctx, _ctx.IsMouseHovered(abs_)); }
		else if (m_bKeyFocus)
		{
			_KEY_OWNER_SLOT* pSlot_ = findKeySlot_(&_ctx, false);
			if (pSlot_ == nullptr || pSlot_->pOwner != this) { m_bKeyFocus = false; }
			else { pSlot_->bSeen = true; }
		}

		// 위/아래 방향키(OS 키 반복 포함) - 보이는 행 안에서 한 칸씩 옮기고 좌클릭과 같은 콜백(keyMove_)을 발화한다.
		// 선택이 없으면 첫 행, 처음/끝 행에서는 아무 일도 없다. 스크롤은 본문 그리기 전에 맞춘다.
		// Space 는 누를 때마다 한 번(키 반복으로 들어오는 에지는 직전 프레임에도 눌려 있었으므로 무시).
		const bool bSpaceDown_ = _ctx.IsKeyDown(DXG_VK_SPACE);
		if (m_bKeyFocus)
		{
			const int nStep_ = (_ctx.IsKeyPressed(DXG_VK_DOWN) ? 1 : 0) - (_ctx.IsKeyPressed(DXG_VK_UP) ? 1 : 0);
			int nTo_ = -1;
			if (nStep_ != 0 && nRows > 0)
			{
				if (m_nSelRow < 0 || m_nSelRow >= nRows) { nTo_ = 0; }
				else if (m_nSelRow + nStep_ >= 0 && m_nSelRow + nStep_ < nRows) { nTo_ = m_nSelRow + nStep_; }
			}
			if (nTo_ >= 0)
			{
				this->keyMove_(nTo_);
				this->ScrollToRow(m_nSelRow);
			}
			if (m_OnSpace && !m_bSpaceHeld && _ctx.IsKeyPressed(DXG_VK_SPACE) && m_nSelRow >= 0 && m_nSelRow < static_cast<int>(m_vRows.size()))
			{
				m_OnSpace(m_nSelRow);
			}
		}
		m_bSpaceHeld = bSpaceDown_;
		// 정착 대기 중인 방향키 이동 - 키를 놓았거나 이동이 멎었으면 최종 행으로 한 번 발화(포커스를 잃은 뒤에도 보류분은 마저 낸다)
		if (m_Settle.bPending
			&& m_Settle.Poll(nowMs_(), m_nKeySettleMs, _ctx.IsKeyDown(DXG_VK_UP) || _ctx.IsKeyDown(DXG_VK_DOWN)))
		{
			this->flushKeyPick_();
		}

		// 휠(본문 위) → 세로 스크롤.
		const float fWheel = _ctx.GetWheelDelta();
		if (bV && fWheel != 0.0f && _ctx.IsMouseHovered(bodyAbs_))
		{
			m_ScrollV.ScrollBy(-fWheel * m_fRowH * 3.0f);
		}

		// 스크롤바 드래그 처리(우측=세로 / 하단=가로). 값 확정 후 본문 레이아웃.
		if (bV)
		{
			m_ScrollV.SetRect(_DXG_RECT(m_Rect.x + fBodyW, m_Rect.y + fHeaderH, m_fScrollbarW, fBodyVisH));
			m_ScrollV.Render(_ctx, _origin);
		}
		if (bH)
		{
			m_ScrollH.SetRect(_DXG_RECT(m_Rect.x, m_Rect.y + fHeaderH + fBodyVisH, fBodyW, m_fScrollbarW));
			m_ScrollH.Render(_ctx, _origin);
		}
		const float fScrollY = m_ScrollV.GetValue();
		const float fScrollX = m_ScrollH.GetValue();

		// 행 클릭 선택(본문 영역, 스크롤바 제외).
		if (m_bEnabled && _ctx.IsMouseClicked(DXG_MOUSE_LEFT) && _ctx.IsMouseHovered(bodyAbs_))
		{
			const float fMy = _ctx.GetMousePos().y;
			const int r = (m_fRowH > 0.0f) ? static_cast<int>(::floorf((fMy - fBodyTop + fScrollY) / m_fRowH)) : -1;
			const bool bCtrl_ = m_bMulti && _ctx.IsKeyDown(DXG_VK_CONTROL);
			const bool bShift_ = m_bMulti && _ctx.IsKeyDown(DXG_VK_SHIFT);
			if (m_vMark.size() != m_vRows.size()) { m_vMark.assign(m_vRows.size(), 0); }
			if (r >= 0 && r < nRows && (bCtrl_ || bShift_))
			{
				if (bShift_)
				{
					const int a_ = (m_nAnchor >= 0 && m_nAnchor < nRows) ? m_nAnchor : r;
					if (!bCtrl_) { std::fill(m_vMark.begin(), m_vMark.end(), static_cast<uint8_t>(0)); }
					for (int i = (std::min)(a_, r); i <= (std::max)(a_, r); ++i) { m_vMark[i] = 1; }
				}
				else
				{
					m_vMark[r] = (m_vMark[r] != 0) ? 0 : 1;
					m_nAnchor = r;
				}
			}
			else
			{
				this->pickRow_(r);
			}
		}

		// 행 더블클릭 - 선택 갱신 후 콜백(차트반영/관심추가 등 호출처 동작). HTS 식.
		if (m_bEnabled && m_OnDblClick && _ctx.IsMouseDoubleClicked(DXG_MOUSE_LEFT) && _ctx.IsMouseHovered(bodyAbs_))
		{
			const float fMy = _ctx.GetMousePos().y;
			const int r = (m_fRowH > 0.0f) ? static_cast<int>(::floorf((fMy - fBodyTop + fScrollY) / m_fRowH)) : -1;
			if (r >= 0 && r < nRows) { m_nSelRow = r; m_OnDblClick(r); }
		}

		// 본문 우클릭 - 행 선택 후 콜백(컨텍스트 메뉴는 호출처 소유). HTS 식.
		if (m_bEnabled && m_OnRightClick && _ctx.IsMouseClicked(DXG_MOUSE_RIGHT)
			&& _ctx.IsMouseHovered(bodyAbs_))
		{
			const _DXG_POINT mp = _ctx.GetMousePos();
			const int r = (m_fRowH > 0.0f)
				? static_cast<int>(::floorf((mp.y - fBodyTop + fScrollY) / m_fRowH)) : -1;
			if (r >= 0 && r < nRows) { m_nSelRow = r; m_Settle.Cancel(); }
			m_OnRightClick(mp.x, mp.y);
		}

		// ── 본문(행) - 클립 후 가시 행만. 가로 스크롤 = 컬럼 x 를 -fScrollX 시프트 ──
		if (fBodyVisH > 0.0f)
		{
			_ctx.PushClipRect(bodyAbs_);
			int firstR = (m_fRowH > 0.0f) ? static_cast<int>(::floorf(fScrollY / m_fRowH)) : 0;
			int lastR  = (m_fRowH > 0.0f) ? static_cast<int>(::ceilf((fScrollY + fBodyVisH) / m_fRowH)) : 0;
			if (firstR < 0) { firstR = 0; }
			for (int r = firstR; r < nRows && r <= lastR; ++r)
			{
				const float fRowY = fBodyTop + static_cast<float>(r) * m_fRowH - fScrollY;
				// 행 기본 배경(선택 > 교대 > 기본).
				_DXG_COLOR base = m_RowBg;
				// 다중 선택이면 표시한 행만 칠한다(Ctrl 클릭으로 뺀 선택 행이 표시된 것처럼 보이지 않게)
				const bool bSel_ = m_bMulti ? (r < static_cast<int>(m_vMark.size()) && m_vMark[r] != 0) : (r == m_nSelRow);
				if (bSel_)                        { base = m_SelBg; }
				else if (m_bRowAlt && (r & 1))    { base = m_RowAltBg; }
				_ctx.FillRect(_DXG_RECT(abs_.x, fRowY, fBodyW, m_fRowH), base);

				const std::vector<_DXG_GRID_CELL>& row = m_vRows[r];
				float fCx = abs_.x - fScrollX;
				for (int c = 0; c < nCols; ++c)
				{
					const float fCw = this->effColW_(c, fBodyW);
					if (fCx >= abs_.x + fBodyW) { break; }		// 우측 밖
					if (fCx + fCw > abs_.x)						// 좌측 밖 컬럼 skip
					{
						const _DXG_GRID_CELL* pCell = (c < static_cast<int>(row.size())) ? &row[c] : nullptr;
						if (pCell != nullptr && pCell->bgColor.A() > 0 && !bSel_)
						{
							_ctx.FillRect(_DXG_RECT(fCx, fRowY, fCw, m_fRowH), pCell->bgColor);
						}
						if (pCell != nullptr && pCell->nBadge != 255u && !pCell->sText.empty()
							&& m_hFont != INVALID_FONT)
						{
							// 배지 셀 - pill(폭 = 텍스트폭 + 12px, 높이 = 행높이 - 6px). 컬럼 정렬을 따른다.
							const _DXG_COLOR bcol = BadgeColor(static_cast<E_DXG_BADGE_KIND>(pCell->nBadge));
							const _DXG_SIZE szb = _ctx.MeasureText(m_hFont, pCell->sText.c_str(), m_fFontScale);
							const float fPh = m_fRowH - 6.0f;
							const float fPw = szb.w + 12.0f;
							float fPx = fCx + m_fCellPad;
							if (m_vCols[c].align == DXG_TEXT_ALIGN_CENTER) { fPx = fCx + (fCw - fPw) * 0.5f; }
							else if (m_vCols[c].align == DXG_TEXT_ALIGN_RIGHT) { fPx = fCx + fCw - fPw - m_fCellPad; }
							const _DXG_RECT rcP(fPx, fRowY + 3.0f, fPw, fPh);
							_ctx.FillRoundRect(rcP, fPh * 0.5f, ThemeTint(bcol));
							_ctx.DrawText(m_hFont,
								_DXG_POINT(rcP.x + (fPw - szb.w) * 0.5f, rcP.y + (fPh - szb.h) * 0.5f),
								pCell->sText.c_str(), bcol, m_fFontScale);
						}
						else if (pCell != nullptr)
						{
							const _DXG_COLOR tcol = bSel_ ? m_SelText : pCell->textColor;
							this->drawCellText_(_ctx, pCell->sText, tcol, fCx, fCw, fRowY, m_fRowH, m_vCols[c].align);
						}
					}
					fCx += fCw;
				}
				if (m_bMulti && !bSel_ && r == m_nSelRow)	// 방향키로 옮긴 선택 행이 표시 집합 밖이면 테두리로 위치만 보인다
				{
					_ctx.DrawRectOutline(_DXG_RECT(abs_.x + 1.0f, fRowY + 1.0f, fBodyW - 2.0f, m_fRowH - 2.0f), m_SelText, 1.0f);
				}
				if (m_bGridLines)
				{
					_ctx.DrawLine(_DXG_POINT(abs_.x, fRowY + m_fRowH),
						_DXG_POINT(abs_.x + fBodyW, fRowY + m_fRowH), m_GridLine, 1.0f);
				}
			}
			// 세로 컬럼 구분선(본문 전체 높이, 가로 스크롤 반영).
			if (m_bGridLines && nCols > 1)
			{
				float fVx = abs_.x - fScrollX;
				for (int c = 0; c < nCols - 1; ++c)
				{
					fVx += this->effColW_(c, fBodyW);
					if (fVx <= abs_.x) { continue; }
					if (fVx >= abs_.x + fBodyW) { break; }
					_ctx.DrawLine(_DXG_POINT(fVx, fBodyTop),
						_DXG_POINT(fVx, fBodyTop + fBodyVisH), m_GridLine, 1.0f);
				}
			}
			_ctx.PopClipRect();
		}

		// ── 헤더 상호작용(정렬 클릭 / 컬럼 경계 리사이즈) ──
		if (m_bHeaderInteract && m_bEnabled && nCols > 0)
		{
			const float fMx = _ctx.GetMousePos().x;
			const float fMy = _ctx.GetMousePos().y;
			if (m_bResizing)
			{
				if (_ctx.IsMouseDown(DXG_MOUSE_LEFT))
				{
					float fNw = m_fResizeStartW + (fMx - m_fResizeStartMx);
					if (fNw < m_fMinColW) { fNw = m_fMinColW; }
					if (m_nResizeCol >= 0 && m_nResizeCol < nCols) { m_vCols[m_nResizeCol].fWidth = fNw; }
				}
				if (_ctx.IsMouseReleased(DXG_MOUSE_LEFT))
				{
					const int nDoneCol_ = m_nResizeCol;
					m_bResizing = false; m_nResizeCol = -1;
					// 놓는 순간 한 번 - 폭이 실제로 바뀐 때만 알린다(호출처가 즉시 영속하는 용도).
					if (m_pColResizedFn != nullptr && nDoneCol_ >= 0 && nDoneCol_ < nCols
						&& m_vCols[nDoneCol_].fWidth != m_fResizeStartW)
					{
						m_pColResizedFn(nDoneCol_, m_vCols[nDoneCol_].fWidth, m_pColResizedCtx);
					}
				}
			}
			else if (fMy >= abs_.y && fMy < abs_.y + fHeaderH && _ctx.IsMouseClicked(DXG_MOUSE_LEFT))
			{
				float fCx = abs_.x - fScrollX;
				int nBorder = -1, nHitCol = -1;
				for (int c = 0; c < nCols; ++c)
				{
					const float fRight = fCx + this->effColW_(c, fBodyW);
					if (std::fabs(fMx - fRight) <= 4.0f && fRight <= abs_.x + fBodyW + 4.0f) { nBorder = c; }
					if (fMx >= fCx && fMx < fRight && fMx < abs_.x + fBodyW) { nHitCol = c; }
					fCx = fRight;
				}
				if (nBorder >= 0)	// 경계 근처 → 리사이즈 시작
				{
					m_bResizing = true; m_nResizeCol = nBorder;
					m_fResizeStartMx = fMx; m_fResizeStartW = m_vCols[nBorder].fWidth;
				}
				else if (nHitCol >= 0 && m_bHeaderSort)	// 컬럼 클릭 → 정렬 토글(m_bHeaderSort=false 면 아무 일도 하지 않는다)
				{
					this->HeaderSortClick(nHitCol);
				}
			}
		}

		// ── 헤더(고정, 가로만 -fScrollX 시프트, 본문폭 클립) ──
		_ctx.FillRect(_DXG_RECT(abs_.x, abs_.y, abs_.w, fHeaderH), m_HeaderBg);
		_ctx.PushClipRect(_DXG_RECT(abs_.x, abs_.y, fBodyW, fHeaderH));
		{
			float fHx = abs_.x - fScrollX;
			for (int c = 0; c < nCols; ++c)
			{
				const float fCw = this->effColW_(c, fBodyW);
				if (fHx >= abs_.x + fBodyW) { break; }
				if (fHx + fCw > abs_.x)
				{
					if (m_bGridLines && c > 0)
					{
						_ctx.DrawLine(_DXG_POINT(fHx, abs_.y), _DXG_POINT(fHx, abs_.y + fHeaderH), m_GridLine, 1.0f);
					}
					this->drawCellText_(_ctx, m_vCols[c].sTitle, m_HeaderText, fHx, fCw, abs_.y, fHeaderH,
						m_bHeaderCenter ? DXG_TEXT_ALIGN_CENTER : m_vCols[c].align);
					if (c == m_nSortCol)	// 정렬 표시 ▲/▼ (우측)
					{
						const float fAx = fHx + fCw - 14.0f;
						const float fAy = abs_.y + fHeaderH * 0.5f;
						_DXG_POINT tri[3];
						if (m_bSortAsc) { tri[0] = { fAx, fAy + 3.0f }; tri[1] = { fAx + 8.0f, fAy + 3.0f }; tri[2] = { fAx + 4.0f, fAy - 3.0f }; }
						else            { tri[0] = { fAx, fAy - 3.0f }; tri[1] = { fAx + 8.0f, fAy - 3.0f }; tri[2] = { fAx + 4.0f, fAy + 3.0f }; }
						_ctx.FillTriangle(tri, m_HeaderText);
					}
				}
				fHx += fCw;
			}
		}
		_ctx.PopClipRect();
		// 헤더 하단선 + 외곽 테두리.
		_ctx.DrawLine(_DXG_POINT(abs_.x, fBodyTop), _DXG_POINT(abs_.x + abs_.w, fBodyTop), m_GridLine, 1.0f);
		_ctx.DrawRectOutline(abs_, m_GridLine, 1.0f);
	}

} // namespace dxgui

// DxgTextUndo.h: 글 입력칸의 되돌리기(Ctrl+Z)와 다시 하기(Ctrl+Y) 기록. 한 줄 편집칸(DxgEditbox)과 메모 칸(DxgMemobox)이 같이 쓴다.
// 프레임마다 Begin(고치기 전) - 편집 - End(고친 뒤) 순서로 부른다. 칸 밖에서 글이 바뀌면 Begin 이 알아채고 기록을 버린다.
// 함정: 묶인 글의 주인이 바뀌었는데 글이 같으면 알 수 없다(둘 다 빈 글 등). 그때는 주인을 바꾸는 쪽이 Reset 을 부른다.
#pragma once

#include <chrono>
#include <string>
#include <utility>
#include <vector>


namespace dxgui
{
	enum class E_DXG_EDIT_OP : unsigned char { OTHER, TYPE, ERASE };	// OTHER = 언제나 한 단계, TYPE·ERASE = 이어지면 한 단계로 묶는다

	class C_DXG_TEXT_UNDO
	{
	private:
		struct _STEP { std::wstring m_sText; size_t m_uCaret; };
		static constexpr size_t kMaxSteps_ = 200;
		static constexpr long long kRunMs_ = 1000;		// 이만큼 쉬었다 치면 새 단계

		std::vector<_STEP> m_vUndo, m_vRedo;
		std::wstring m_sLast;			// 마지막으로 본 글
		size_t m_uBefore = 0;			// 이번 편집 직전의 캐럿
		size_t m_uRunCaret = 0;			// 이어 치기가 끝난 자리
		E_DXG_EDIT_OP m_eRun = E_DXG_EDIT_OP::OTHER;
		std::chrono::steady_clock::time_point m_tRun{};

		bool move_(std::vector<_STEP>* _pFrom, std::vector<_STEP>* _pTo, std::wstring* _pText, size_t* _pCaret)
		{
			m_eRun = E_DXG_EDIT_OP::OTHER;
			if (_pFrom->empty()) { return false; }
			_STEP step_ = std::move(_pFrom->back());
			_pFrom->pop_back();
			_pTo->push_back(_STEP{ *_pText, *_pCaret });
			*_pText = step_.m_sText;
			*_pCaret = step_.m_uCaret;
			m_sLast = std::move(step_.m_sText);
			return true;
		}

	public:
		void Reset(const std::wstring& _sText)
		{
			m_vUndo.clear();
			m_vRedo.clear();
			m_sLast = _sText;
			m_eRun = E_DXG_EDIT_OP::OTHER;
		}

		void Begin(const std::wstring& _sText, size_t _uCaret)
		{
			if (_sText != m_sLast) { this->Reset(_sText); }
			m_uBefore = _uCaret;
		}

		void End(const std::wstring& _sText, size_t _uCaret, E_DXG_EDIT_OP _eOp)
		{
			if (_sText == m_sLast) { return; }
			const auto tNow_ = std::chrono::steady_clock::now();
			const bool bRun_ = _eOp != E_DXG_EDIT_OP::OTHER && _eOp == m_eRun && m_uBefore == m_uRunCaret && tNow_ - m_tRun < std::chrono::milliseconds(kRunMs_);
			if (!bRun_)
			{
				if (m_vUndo.size() >= kMaxSteps_) { m_vUndo.erase(m_vUndo.begin()); }
				m_vUndo.push_back(_STEP{ m_sLast, m_uBefore });
			}
			m_vRedo.clear();
			// 낱말마다 끊는다: 공백을 친 뒤의 글자는 새 단계
			m_eRun = (_eOp == E_DXG_EDIT_OP::TYPE && _uCaret > 0 && _sText[_uCaret - 1] == L' ') ? E_DXG_EDIT_OP::OTHER : _eOp;
			m_uRunCaret = _uCaret;
			m_tRun = tNow_;
			m_sLast = _sText;
		}

		bool Undo(std::wstring* _pText, size_t* _pCaret) { return this->move_(&m_vUndo, &m_vRedo, _pText, _pCaret); }
		bool Redo(std::wstring* _pText, size_t* _pCaret) { return this->move_(&m_vRedo, &m_vUndo, _pText, _pCaret); }
	};
}

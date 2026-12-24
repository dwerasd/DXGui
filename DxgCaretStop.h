// DxgCaretStop.h: 캐럿이 설 수 있는 자리 계산 - 서로게이트 쌍(UTF-16 두 단위로 적는 한 글자)을 가운데에서 자르지 않는다.
// 한 줄 편집칸(DxgEditbox)과 메모 칸(DxgMemobox)이 같이 쓴다.
#pragma once

#include <string>


namespace dxgui
{
	inline bool isHi_(wchar_t _c) { return _c >= 0xD800 && _c <= 0xDBFF; }
	inline bool isLo_(wchar_t _c) { return _c >= 0xDC00 && _c <= 0xDFFF; }

	// 캐럿 자리가 서로게이트 쌍 가운데면 쌍 앞으로 맞춘다
	inline size_t snapStop_(const std::wstring& _s, size_t _u)
	{
		if (_u > 0 && _u < _s.size() && isLo_(_s[_u]) && isHi_(_s[_u - 1])) { return _u - 1; }
		return _u;
	}

	// 한 글자(서로게이트 쌍은 쌍째) 앞·뒤 캐럿 자리
	inline size_t prevStop_(const std::wstring& _s, size_t _u)
	{
		if (_u == 0) { return 0; }
		if (_u >= 2 && isLo_(_s[_u - 1]) && isHi_(_s[_u - 2])) { return _u - 2; }
		return _u - 1;
	}

	inline size_t nextStop_(const std::wstring& _s, size_t _u)
	{
		if (_u >= _s.size()) { return _s.size(); }
		if (_u + 1 < _s.size() && isHi_(_s[_u]) && isLo_(_s[_u + 1])) { return _u + 2; }
		return _u + 1;
	}
}

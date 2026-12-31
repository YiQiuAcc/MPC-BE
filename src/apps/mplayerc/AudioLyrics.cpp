/*
 * (C) 2026 see Authors.txt
 *
 * This file is part of MPC-BE.
 *
 * MPC-BE is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * MPC-BE is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "stdafx.h"
#include "AudioLyrics.h"

namespace {

bool IsSpaceW(wchar_t c)
{
	return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x3000 || c == 0xFEFF;
}

std::wstring TrimW(const std::wstring& s)
{
	size_t b = 0;
	while (b < s.size() && IsSpaceW(s[b])) {
		++b;
	}
	size_t e = s.size();
	while (e > b && IsSpaceW(s[e - 1])) {
		--e;
	}
	return s.substr(b, e - b);
}

bool DecodeWithCodePage(UINT cp, const char* data, int length, std::wstring& out)
{
	if (length <= 0) {
		out.clear();
		return true;
	}

	UINT flags = MB_ERR_INVALID_CHARS;
	int count = ::MultiByteToWideChar(cp, flags, data, length, nullptr, 0);
	if (count <= 0) {
		if (::GetLastError() == ERROR_NO_UNICODE_TRANSLATION) {
			return false;
		}
		flags = 0;
		count = ::MultiByteToWideChar(cp, flags, data, length, nullptr, 0);
		if (count <= 0) {
			return false;
		}
	}

	out.resize((size_t)count);
	return ::MultiByteToWideChar(cp, flags, data, length, out.data(), count) > 0;
}

bool DecodeBytes(const std::vector<BYTE>& data, std::wstring& out)
{
	const BYTE* p = data.data();
	const size_t size = data.size();

	if (size >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) {
		return DecodeWithCodePage(CP_UTF8, reinterpret_cast<const char*>(p + 3), (int)(size - 3), out);
	}
	if (size >= 2 && p[0] == 0xFF && p[1] == 0xFE) {
		const size_t chars = (size - 2) / 2;
		out.resize(chars);
		if (chars) {
			memcpy(out.data(), p + 2, chars * sizeof(wchar_t));
		}
		return true;
	}
	if (size >= 2 && p[0] == 0xFE && p[1] == 0xFF) {
		const size_t chars = (size - 2) / 2;
		out.resize(chars);
		for (size_t i = 0; i < chars; ++i) {
			out[i] = (wchar_t)((p[2 + i * 2] << 8) | p[2 + i * 2 + 1]);
		}
		return true;
	}

	if (size == 0) {
		out.clear();
		return true;
	}

	const char* text = reinterpret_cast<const char*>(p);
	const int len = (int)size;
	if (DecodeWithCodePage(CP_UTF8, text, len, out)) {
		return true;
	}
	if (DecodeWithCodePage(932, text, len, out)) {
		return true;
	}
	if (DecodeWithCodePage(54936, text, len, out)) {
		return true;
	}
	return DecodeWithCodePage(CP_ACP, text, len, out);
}

bool ParseDigits(const std::wstring& s, size_t begin, size_t end, int& value)
{
	if (begin >= end) {
		return false;
	}
	int v = 0;
	for (size_t i = begin; i < end; ++i) {
		if (s[i] < L'0' || s[i] > L'9') {
			return false;
		}
		v = v * 10 + (s[i] - L'0');
		if (v > 10000000) {
			return false;
		}
	}
	value = v;
	return true;
}

bool ParseTimeTag(const std::wstring& tag, int64_t& timeMs)
{
	const size_t colon = tag.find(L':');
	if (colon == std::wstring::npos) {
		return false;
	}
	int minutes = 0;
	if (!ParseDigits(tag, 0, colon, minutes)) {
		return false;
	}

	const size_t secStart = colon + 1;
	const size_t sep = tag.find_first_of(L".:,", secStart);
	const size_t secEnd = (sep == std::wstring::npos) ? tag.size() : sep;
	int seconds = 0;
	if (!ParseDigits(tag, secStart, secEnd, seconds)) {
		return false;
	}

	int millis = 0;
	if (sep != std::wstring::npos) {
		const size_t fracStart = sep + 1;
		const size_t digits = tag.size() - fracStart;
		if (digits == 0 || digits > 3) {
			return false;
		}
		int frac = 0;
		if (!ParseDigits(tag, fracStart, tag.size(), frac)) {
			return false;
		}
		millis = digits == 1 ? frac * 100 : (digits == 2 ? frac * 10 : frac);
	}

	timeMs = (int64_t)minutes * 60000 + (int64_t)seconds * 1000 + millis;
	return true;
}

bool ParseOffsetTag(const std::wstring& tag, long& offset)
{
	std::wstring lower;
	lower.reserve(tag.size());
	for (wchar_t c : tag) {
		lower.push_back((wchar_t)towlower(c));
	}
	if (lower.compare(0, 7, L"offset:") != 0) {
		return false;
	}
	const std::wstring value = TrimW(lower.substr(7));
	if (value.empty()) {
		return false;
	}
	wchar_t* end = nullptr;
	const long v = wcstol(value.c_str(), &end, 10);
	if (end == value.c_str()) {
		return false;
	}
	offset = v;
	return true;
}

void ParseLine(const std::wstring& raw, long& offset, std::vector<LyricLine>& out)
{
	const std::wstring line = TrimW(raw);
	if (line.empty()) {
		return;
	}

	size_t pos = 0;
	std::vector<int64_t> times;
	while (pos < line.size() && line[pos] == L'[') {
		const size_t close = line.find(L']', pos + 1);
		if (close == std::wstring::npos) {
			break;
		}
		const std::wstring tag = line.substr(pos + 1, close - pos - 1);
		int64_t ms = 0;
		if (ParseTimeTag(tag, ms)) {
			times.push_back(ms);
			pos = close + 1;
			continue;
		}
		if (times.empty()) {
			long off = 0;
			if (ParseOffsetTag(tag, off)) {
				offset = off;
			}
			return;
		}
		break;
	}

	if (times.empty()) {
		return;
	}

	const std::wstring text = TrimW(line.substr(pos));
	for (const int64_t ms : times) {
		LyricLine lyric;
		lyric.timeMs = ms;
		lyric.text = CStringW(text.c_str());
		out.push_back(std::move(lyric));
	}
}

} // namespace

void CAudioLyrics::Clear()
{
	m_lines.clear();
}

bool CAudioLyrics::LoadFile(const CStringW& path)
{
	m_lines.clear();

	if (path.IsEmpty()) {
		return false;
	}

	HANDLE hFile = ::CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (hFile == INVALID_HANDLE_VALUE) {
		return false;
	}

	LARGE_INTEGER fileSize = {};
	if (!::GetFileSizeEx(hFile, &fileSize) || fileSize.QuadPart <= 0 || fileSize.QuadPart > 4 * 1024 * 1024) {
		::CloseHandle(hFile);
		return false;
	}

	std::vector<BYTE> data((size_t)fileSize.QuadPart);
	DWORD bytesRead = 0;
	const BOOL ok = ::ReadFile(hFile, data.data(), (DWORD)data.size(), &bytesRead, nullptr);
	::CloseHandle(hFile);
	if (!ok || bytesRead == 0) {
		return false;
	}
	data.resize(bytesRead);

	std::wstring text;
	if (!DecodeBytes(data, text) || text.empty()) {
		return false;
	}

	long offset = 0;
	std::vector<LyricLine> lines;
	size_t start = 0;
	while (start <= text.size()) {
		size_t end = text.find_first_of(L"\r\n", start);
		if (end == std::wstring::npos) {
			end = text.size();
		}
		ParseLine(text.substr(start, end - start), offset, lines);
		if (end >= text.size()) {
			break;
		}
		if (text[end] == L'\r' && end + 1 < text.size() && text[end + 1] == L'\n') {
			start = end + 2;
		} else {
			start = end + 1;
		}
	}

	if (lines.empty()) {
		return false;
	}

	for (auto& line : lines) {
		line.timeMs -= offset;
		if (line.timeMs < 0) {
			line.timeMs = 0;
		}
	}
	std::stable_sort(lines.begin(), lines.end(), [](const LyricLine& a, const LyricLine& b) {
		return a.timeMs < b.timeMs;
	});

	m_lines = std::move(lines);
	return true;
}

const LyricLine* CAudioLyrics::GetLine(int index) const
{
	if (index < 0 || (size_t)index >= m_lines.size()) {
		return nullptr;
	}
	return &m_lines[(size_t)index];
}

int CAudioLyrics::FindLine(int64_t timeMs) const
{
	if (m_lines.empty() || timeMs < m_lines.front().timeMs) {
		return -1;
	}
	const auto it = std::upper_bound(m_lines.begin(), m_lines.end(), timeMs,
		[](int64_t t, const LyricLine& line) {
			return t < line.timeMs;
		});
	return (int)(it - m_lines.begin()) - 1;
}

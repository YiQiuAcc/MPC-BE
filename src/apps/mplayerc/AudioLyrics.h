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

#pragma once

struct LyricLine {
	int64_t timeMs = 0;
	CStringW text;
};

class CAudioLyrics
{
	std::vector<LyricLine> m_lines;

public:
	void Clear();
	bool LoadFile(const CStringW& path);

	bool IsEmpty() const { return m_lines.empty(); }
	const std::vector<LyricLine>& GetLines() const { return m_lines; }
	const LyricLine* GetLine(int index) const;
	int FindLine(int64_t timeMs) const;
};

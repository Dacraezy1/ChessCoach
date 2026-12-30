// mastery.hpp - turns graded lesson activities into a mastery stage and a review schedule.
#pragma once
#include "lessons.hpp"
#include "progress.hpp"

namespace ch {

enum class Stage { New, Read, Practised, Mastered };

struct LessonMastery {
	Stage stage = Stage::New;
	int score = 0;          // average best score over all graded pages (unattempted = 0)
	int graded = 0, done = 0;
	bool reviewDue = false; // mastered more than two weeks ago, or started and left weak for two days
};

inline std::string pageKey(const std::string &lesson, size_t page) { return lesson + "#" + std::to_string(page); }

inline LessonMastery lessonMastery(const Progress &p, const Lesson &l, long now = (long)std::time(nullptr)) {
	LessonMastery m;
	int sum = 0;
	long last = 0;
	for (size_t i = 0; i < l.pages.size(); i++) {
		if (!l.pages[i].graded()) continue;
		m.graded++;
		auto it = p.mastery.find(pageKey(l.id, i));
		if (it == p.mastery.end()) continue;
		m.done++;
		sum += it->second.best;
		last = std::max(last, it->second.last);
	}
	m.score = m.graded ? sum / m.graded : 0;
	if (m.graded && m.score >= 80) m.stage = Stage::Mastered;
	else if (m.done && m.score >= 50) m.stage = Stage::Practised;
	else if (m.done || p.lessonsDone.count(l.id)) m.stage = Stage::Read;
	const long day = 24 * 3600;
	m.reviewDue = m.done && ((m.stage == Stage::Mastered && now - last > 14 * day) || (m.stage != Stage::Mastered && now - last > 2 * day));
	return m;
}

inline const char *stageName(Stage s) {
	static const char *n[] = {"not started", "read", "practised", "mastered"};
	return n[(int)s];
}
inline const char *stageMark(Stage s) { // list marker (UTF-8)
	static const char *n[] = {"   ", "\xE2\x9C\x93 ", "\xE2\x98\x85 ", "\xE2\x98\x85\xE2\x98\x85 "};
	return n[(int)s];
}

} // namespace ch

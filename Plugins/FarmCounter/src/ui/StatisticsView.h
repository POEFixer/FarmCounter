#pragma once
#include <memory>

struct SettingsDeps;

// The Statistics tab. It keeps indices and database ids of runs, never pointers: the tracker owns the
// history and changes it.
class StatisticsView {
public:
    StatisticsView();
    ~StatisticsView();
    StatisticsView(const StatisticsView&) = delete;
    StatisticsView& operator=(const StatisticsView&) = delete;
    void Draw(const SettingsDeps& dependencies);
private:
    struct State;
    std::unique_ptr<State> m_state;
};

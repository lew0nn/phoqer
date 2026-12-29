#include "History.h"

namespace phoqer::ui
{
ParamHistory::ParamHistory(juce::AudioProcessor& processor, std::vector<Extra> beside)
    : parameters(processor.getParameters()), extras(std::move(beside)), touched(static_cast<size_t>(parameters.size()))
{
    for (auto* p : parameters) p->addListener(this);
}

ParamHistory::~ParamHistory()
{
    for (auto* p : parameters) p->removeListener(this);
}

ParamHistory::Snapshot ParamHistory::capture() const
{
    Snapshot s;
    s.values.reserve(static_cast<size_t>(parameters.size()));
    for (auto* p : parameters) s.values.push_back(p->getValue());
    for (const auto& e : extras) s.extras.add(e.save());
    return s;
}

void ParamHistory::restore(const Snapshot& from, const Snapshot& to)
{
    const juce::ScopedValueSetter<bool> quiet(busy, true);
    for (size_t i = 0; i < to.values.size(); ++i)
    {
        if (juce::exactlyEqual(from.values[i], to.values[i])) continue;
        auto* p = parameters[static_cast<int>(i)];
        p->beginChangeGesture();
        p->setValueNotifyingHost(to.values[i]);
        p->endChangeGesture();
    }
    for (int i = 0; i < to.extras.size(); ++i)
        if (from.extras[i] != to.extras[i]) extras[static_cast<size_t>(i)].restore(to.extras[i]);
}

void ParamHistory::record(Snapshot before, Snapshot after)
{
    if (before == after) return;                           // a click that changed nothing
    undoSteps.push_back({ std::move(before), std::move(after) });
    if (undoSteps.size() > maxSteps) undoSteps.erase(undoSteps.begin());
    redoSteps.clear();
}

void ParamHistory::parameterGestureChanged(int index, bool starting)
{
    if (busy || ! juce::MessageManager::existsAndIsCurrentThread()) return;
    if (starting)
    {
        if (openGestures++ == 0) { beforeGesture = capture(); touched.assign(touched.size(), false); }
        if (juce::isPositiveAndBelow(index, static_cast<int>(touched.size()))) touched[static_cast<size_t>(index)] = true;
    }
    else if (openGestures > 0 && --openGestures == 0)
    {
        auto after = capture();
        for (size_t i = 0; i < touched.size(); ++i)
            if (! touched[i]) after.values[i] = beforeGesture.values[i];     // moved by the DAW during the drag: not part of it
        record(beforeGesture, std::move(after));
    }
}

void ParamHistory::performAsOne(const std::function<void()>& change)
{
    if (busy) { change(); return; }
    auto before = capture();
    {
        const juce::ScopedValueSetter<bool> quiet(busy, true);
        change();
    }
    record(std::move(before), capture());
}

void ParamHistory::undo()
{
    if (undoSteps.empty()) return;
    redoSteps.push_back(std::move(undoSteps.back()));
    undoSteps.pop_back();
    restore(redoSteps.back().after, redoSteps.back().before);
}

void ParamHistory::redo()
{
    if (redoSteps.empty()) return;
    undoSteps.push_back(std::move(redoSteps.back()));
    redoSteps.pop_back();
    restore(undoSteps.back().before, undoSteps.back().after);
}
}

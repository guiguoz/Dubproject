#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace ui {

class AutoMixBadge : public juce::Component, private juce::Timer
{
public:
    enum class State { Disabled, Working, Active };

    AutoMixBadge() = default;
    ~AutoMixBadge() override { stopTimer(); }

    void setState(State s)
    {
        if (s == state_) return;
        state_ = s;
        blink_ = false;
        if (s == State::Working)
            startTimerHz(2);
        else
            stopTimer();
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced(4.f, 4.f);

        juce::Colour bg, fg;
        juce::String label;

        switch (state_)
        {
            case State::Working:
                bg    = juce::Colour(0xFF7A3800u);
                fg    = juce::Colour(0xFFFF9933u);
                label = blink_ ? "AUTO MIX  * * *" : "AUTO MIX  ...";
                break;
            case State::Active:
                bg    = juce::Colour(0xFF0A3320u);
                fg    = juce::Colour(0xFF00DD66u);
                label = "AUTO MIX  ON";
                break;
            default:
                bg    = juce::Colour(0xFF1A1A1Au);
                fg    = juce::Colour(0xFF555555u);
                label = "AUTO MIX  OFF";
                break;
        }

        g.setColour(bg);
        g.fillRoundedRectangle(bounds, 6.f);

        g.setColour(fg.withAlpha(0.35f));
        g.drawRoundedRectangle(bounds, 6.f, 1.f);

        g.setColour(fg);
        g.setFont(juce::Font(juce::FontOptions{}.withHeight(13.f).withStyle("Bold")));
        g.drawText(label, bounds, juce::Justification::centred, false);
    }

private:
    State state_ { State::Disabled };
    bool  blink_ { false };

    void timerCallback() override
    {
        blink_ = !blink_;
        repaint();
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AutoMixBadge)
};

} // namespace ui

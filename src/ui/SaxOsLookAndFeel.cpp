#include "SaxOsLookAndFeel.h"
#include "Colours.h"

namespace ui {

SaxOsLookAndFeel::SaxOsLookAndFeel()
{
    // ── Global colours (Satin Dark & Bleu Glacier) ───────────────────────────
    setColour(juce::ResizableWindow::backgroundColourId,        juce::Colour(0xFF060B10));
    setColour(juce::Label::textColourId,                        juce::Colour(0xFFF3F4F6));
    setColour(juce::Slider::thumbColourId,                      accent_);
    setColour(juce::Slider::rotarySliderFillColourId,           accent_);
    setColour(juce::TextButton::textColourOffId,                juce::Colour(0xFFF3F4F6));
    setColour(juce::TextButton::buttonColourId,                 juce::Colour(0xFF152836));
    setColour(juce::TextButton::buttonOnColourId,               juce::Colour(0xFF0E7490));
    setColour(juce::PopupMenu::backgroundColourId,              juce::Colour(0xFF101F2B));
    setColour(juce::PopupMenu::textColourId,                    juce::Colour(0xFFF3F4F6));
    setColour(juce::PopupMenu::highlightedBackgroundColourId,   juce::Colour(0xFF193547));
}

// ─────────────────────────────────────────────────────────────────────────────
// Knob — satin ring with glacier accent
// ─────────────────────────────────────────────────────────────────────────────

void SaxOsLookAndFeel::drawRotarySlider(juce::Graphics& g,
                                        int x, int y, int width, int height,
                                        float sliderPos,
                                        float rotaryStartAngle,
                                        float rotaryEndAngle,
                                        juce::Slider& slider)
{
    juce::ignoreUnused(slider);

    const float radius  = juce::jmin(static_cast<float>(width),
                                     static_cast<float>(height)) * 0.42f;
    const float centreX = static_cast<float>(x) + static_cast<float>(width)  * 0.5f;
    const float centreY = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
    const float angle   = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

    // ── Soft ambient glow ─────────────────────────────────────────────────
    g.setColour(accent_.withAlpha(0.08f));
    g.fillEllipse(centreX - radius * 1.5f, centreY - radius * 1.5f,
                  radius * 3.0f, radius * 3.0f);

    // ── Background circle (satin gradient) ───────────────────────────────
    {
        juce::ColourGradient bg(juce::Colour(0xFF193547), centreX - radius, centreY - radius,
                                juce::Colour(0xFF101F2B), centreX + radius, centreY + radius, false);
        g.setGradientFill(bg);
        g.fillEllipse(centreX - radius, centreY - radius, radius * 2.0f, radius * 2.0f);
    }

    // ── Inset highlight (reflet satiné) ──────────────────────────────────
    g.setColour(juce::Colours::white.withAlpha(0.07f));
    g.drawEllipse(centreX - radius + 2.f, centreY - radius + 1.f,
                  (radius - 2.f) * 2.0f, (radius - 1.f) * 2.0f, 1.0f);

    // ── Track arc ────────────────────────────────────────────────────────
    {
        juce::Path track;
        track.addCentredArc(centreX, centreY, radius * 0.78f, radius * 0.78f,
                            0.0f, rotaryStartAngle, rotaryEndAngle, true);
        g.setColour(juce::Colour(0xFF193547));
        g.strokePath(track, juce::PathStrokeType(radius * 0.12f,
                     juce::PathStrokeType::curved,
                     juce::PathStrokeType::rounded));
    }

    // ── Value arc (glacier accent) ────────────────────────────────────────
    {
        juce::Path arc;
        arc.addCentredArc(centreX, centreY, radius * 0.78f, radius * 0.78f,
                          0.0f, rotaryStartAngle, angle, true);

        g.setColour(accent_.withAlpha(0.18f));
        g.strokePath(arc, juce::PathStrokeType(radius * 0.24f,
                     juce::PathStrokeType::curved,
                     juce::PathStrokeType::rounded));

        juce::ColourGradient ag(accent_.withAlpha(0.95f), centreX, centreY - radius,
                                accent_.darker(0.4f), centreX, centreY + radius, false);
        g.setGradientFill(ag);
        g.strokePath(arc, juce::PathStrokeType(radius * 0.12f,
                     juce::PathStrokeType::curved,
                     juce::PathStrokeType::rounded));
    }

    // ── Pointer dot ──────────────────────────────────────────────────────
    {
        const float dotR = radius * 0.12f;
        const float dotX = centreX + std::cos(angle) * (radius * 0.55f);
        const float dotY = centreY + std::sin(angle) * (radius * 0.55f);

        g.setColour(accent_.withAlpha(0.35f));
        g.fillEllipse(dotX - dotR * 2.0f, dotY - dotR * 2.0f,
                      dotR * 4.0f, dotR * 4.0f);

        g.setColour(juce::Colours::white);
        g.fillEllipse(dotX - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f);
    }

    // ── Outer ring ────────────────────────────────────────────────────────
    g.setColour(juce::Colour(0xFF193547));
    g.drawEllipse(centreX - radius, centreY - radius, radius * 2.0f, radius * 2.0f, 1.5f);
}

// ─────────────────────────────────────────────────────────────────────────────
// Button — satin gradient + glacier border
// ─────────────────────────────────────────────────────────────────────────────

void SaxOsLookAndFeel::drawButtonBackground(juce::Graphics& g,
                                             juce::Button& button,
                                             const juce::Colour& backgroundColour,
                                             bool isHighlighted,
                                             bool isButtonDown)
{
    auto bounds = button.getLocalBounds().toFloat().reduced(1.5f);
    static constexpr float cr = 6.0f;

    const bool isActive = button.getClickingTogglesState() && button.getToggleState();

    // ── Glow passes ──────────────────────────────────────────────────────
    if (isActive)
    {
        g.setColour(backgroundColour.withAlpha(0.30f));
        g.fillRoundedRectangle(bounds.expanded(4.f), cr + 3.f);
        g.setColour(backgroundColour.withAlpha(0.18f));
        g.fillRoundedRectangle(bounds.expanded(2.f), cr + 1.f);
    }
    else if (isButtonDown)
    {
        g.setColour(accent_.withAlpha(0.22f));
        g.fillRoundedRectangle(bounds.expanded(3.f), cr + 2.f);
    }
    else if (isHighlighted)
    {
        g.setColour(accent_.withAlpha(0.07f));
        g.fillRoundedRectangle(bounds.expanded(4.f), cr + 3.f);
    }

    // ── Satin gradient body ───────────────────────────────────────────────
    {
        juce::Colour top, bot;
        if (isActive || isButtonDown)
        {
            // backgroundColour = buttonOnColourId (per-track colour for step pads,
            // glacier cyan for sidebar toggles)
            top = backgroundColour.brighter(0.15f);
            bot = backgroundColour.darker(0.25f);
        }
        else if (isHighlighted)
        {
            top = juce::Colour(0xFF1B3447);
            bot = juce::Colour(0xFF10202E);
        }
        else
        {
            top = juce::Colour(0xFF152836);
            bot = juce::Colour(0xFF0B1620);
        }
        juce::ColourGradient bg(top, bounds.getTopLeft(), bot, bounds.getBottomLeft(), false);
        g.setGradientFill(bg);
        g.fillRoundedRectangle(bounds, cr);
    }

    // ── Inset highlight (reflet satiné — ligne lumineuse en haut) ─────────
    g.setColour(juce::Colours::white.withAlpha(isActive ? 0.18f : 0.07f));
    g.drawLine(bounds.getX() + cr, bounds.getY() + 1.5f,
               bounds.getRight() - cr, bounds.getY() + 1.5f, 1.0f);

    // ── Border glacier ────────────────────────────────────────────────────
    juce::Colour borderCol;
    if (isActive)
        borderCol = accent_;                                     // #22D3EE plein
    else if (isButtonDown)
        borderCol = accent_.withAlpha(0.80f);
    else if (isHighlighted)
        borderCol = juce::Colour(0xFF67E8F9).withAlpha(0.72f);  // glacier clair
    else
        borderCol = accent_.withAlpha(0.32f);                   // rgba(34,211,238,0.32)

    g.setColour(borderCol);
    g.drawRoundedRectangle(bounds, cr, isActive ? 1.5f : 1.0f);
}

void SaxOsLookAndFeel::drawButtonText(juce::Graphics& g,
                                       juce::TextButton& button,
                                       bool isHighlighted,
                                       bool isButtonDown)
{
    juce::ignoreUnused(isHighlighted);
    auto bounds = button.getLocalBounds();
    auto text   = button.getButtonText();

    const bool isActive = button.getClickingTogglesState() && button.getToggleState();

    juce::Colour textCol;
    if (isButtonDown || isActive)
        textCol = juce::Colour(0xFF060B10);
    else
        textCol = button.findColour(juce::TextButton::textColourOffId);

    g.setColour(textCol);
    const float fh = std::max(9.f, static_cast<float>(bounds.getHeight()) * 0.42f);
    g.setFont(juce::Font(juce::FontOptions{}.withHeight(fh).withStyle("Bold")));
    g.drawFittedText(text, bounds, juce::Justification::centred, 1);
}

// ─────────────────────────────────────────────────────────────────────────────
// Toggle button — round checkbox, glacier ON
// ─────────────────────────────────────────────────────────────────────────────

void SaxOsLookAndFeel::drawToggleButton(juce::Graphics& g,
                                         juce::ToggleButton& button,
                                         bool isMouseOverButton,
                                         bool isButtonDown)
{
    juce::ignoreUnused(isMouseOverButton, isButtonDown);

    const bool  isOn = button.getToggleState();
    const float size = juce::jmin(static_cast<float>(button.getHeight()),
                                  static_cast<float>(button.getWidth())) * 0.55f;
    const float cx = static_cast<float>(button.getWidth())  * 0.5f;
    const float cy = static_cast<float>(button.getHeight()) * 0.5f;
    const float r  = size * 0.5f;

    // Track ring
    g.setColour(juce::Colour(0xFF193547));
    g.drawEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f, 2.0f);

    if (isOn)
    {
        g.setColour(accent_);
        g.fillEllipse(cx - r * 0.65f, cy - r * 0.65f, r * 1.3f, r * 1.3f);

        g.setColour(accent_.withAlpha(0.3f));
        g.fillEllipse(cx - r * 1.2f, cy - r * 1.2f, r * 2.4f, r * 2.4f);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Popup menus — dark satin, rounded, glacier tick
// ─────────────────────────────────────────────────────────────────────────────

void SaxOsLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height)
{
    auto bounds = juce::Rectangle<float>(0, 0, static_cast<float>(width),
                                                static_cast<float>(height));
    g.setColour(juce::Colour(0xFF101F2B));
    g.fillRoundedRectangle(bounds.reduced(1.0f), 4.0f);
    g.setColour(juce::Colour(0xFF193547));
    g.drawRoundedRectangle(bounds.reduced(1.0f), 4.0f, 1.0f);
}

void SaxOsLookAndFeel::drawPopupMenuItem(juce::Graphics& g,
                                          const juce::Rectangle<int>& area,
                                          bool isSeparator,
                                          bool isActive,
                                          bool isHighlighted,
                                          bool isTicked,
                                          bool hasSubMenu,
                                          const juce::String& text,
                                          const juce::String& shortcutKeyText,
                                          const juce::Drawable* icon,
                                          const juce::Colour* textColour)
{
    juce::ignoreUnused(hasSubMenu, shortcutKeyText, icon);

    if (isSeparator)
    {
        g.setColour(juce::Colour(0xFF193547));
        g.fillRect(area.reduced(6, 1).withY(area.getCentreY()).withHeight(1));
        return;
    }

    if (isHighlighted && isActive)
    {
        g.setColour(juce::Colour(0xFF1B3447));
        g.fillRect(area);
    }

    if (isTicked)
    {
        g.setColour(accent_);
        g.fillRoundedRectangle(static_cast<float>(area.getX()) + 4.0f,
                               static_cast<float>(area.getCentreY()) - 4.0f,
                               8.0f, 8.0f, 2.0f);
    }

    g.setColour(textColour ? *textColour
                : (isActive ? juce::Colour(0xFFF3F4F6) : juce::Colour(0xFF94AAB8)));
    g.setFont(juce::Font(juce::FontOptions{}.withHeight(13.0f)));
    g.drawFittedText(text, area.withX(20).withTrimmedRight(10),
                     juce::Justification::centredLeft, 1);
}

} // namespace ui

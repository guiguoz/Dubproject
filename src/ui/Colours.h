#pragma once

#include <JuceHeader.h>

namespace ui {

// ─────────────────────────────────────────────────────────────────────────────
// SaxFXColours — Satin Dark & Bleu Glacier palette
// ─────────────────────────────────────────────────────────────────────────────
namespace SaxFXColours
{
    // ── Surfaces ──────────────────────────────────────────────────────────────
    inline const juce::Colour background    { 0xFF060B10 };  // fond global + VU track
    inline const juce::Colour cardBody      { 0xFF101F2B };  // top du dégradé satin panel
    inline const juce::Colour cardBorder    { 0xFF193547 };  // séparateurs + bordures pads
    inline const juce::Colour knobTrack     { 0xFF193547 };
    inline const juce::Colour textPrimary   { 0xFFF3F4F6 };
    inline const juce::Colour textSecondary { 0xFF94AAB8 };

    // ── AI / branding ─────────────────────────────────────────────────────────
    inline const juce::Colour aiBadge      { 0xFF67E8F9 };  // accent typo + NeonButton default

    // ── VU meter gradient stops (bottom → top) — bleu glacier ────────────────
    inline const juce::Colour vuLow  { 0xFF06B6D4 };  // cyan-600
    inline const juce::Colour vuMid  { 0xFF22D3EE };  // cyan-400
    inline const juce::Colour vuHigh { 0xFF38BDF8 };  // sky-400

    // ── Additional surface / glow colours ────────────────────────────────────
    inline const juce::Colour bgInput   { 0xFF04080C };  // zones encastrées (inset)
    inline const juce::Colour bgHover   { 0xFF1B3447 };
    inline const juce::Colour neonCyan  { 0xFF22D3EE };  // LED active + glow
    inline const juce::Colour glowGreen { 0x4467E8F9 };  // badge glow
    inline const juce::Colour glowCyan  { 0x8022D3EE };

    // ── Satin panel ───────────────────────────────────────────────────────────
    inline const juce::Colour satinBottom { 0xFF070E14 };  // fond panneau bas
    inline const juce::Colour insetBorder { 0xFF193547 };  // bordure zones encastrées

} // namespace SaxFXColours
} // namespace ui

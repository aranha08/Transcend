// Transcend - minimal look with knobs inspired by vintage analog synth panels:
// knurled skirt, flat cap, pointer line, printed 0-10 scale, and high-contrast
// "LCD" value readouts. All colours come from the active skin.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>

namespace ui
{
/** One complete colour scheme. Every colour the UI paints comes from the active skin. */
struct Skin
{
    juce::String name;
    juce::Colour bg, panel, panelEdge;       // window, panels, panel outlines
    juce::Colour text, dim;                  // printed text, secondary text
    juce::Colour cut, boost;                 // attenuation / emphasis accents
    juce::Colour lcd, lcdText;               // value readouts, combo boxes
    juce::Colour screen, screenGrid, screenText, screenDim, spectrumFill; // the central display
    juce::Colour knobSkirtTop, knobSkirtBottom, knobCapTop, knobCapBottom, knobPointer;
    juce::Colour button, buttonText;         // unlit buttons
};

/** Built-in skins. The first one is the default. */
inline const std::vector<Skin>& skins()
{
    using C = juce::Colour;
    static const std::vector<Skin> all {
        { "Midnight",
          C (0xff121315), C (0xff1a1b1e), C (0xff2c2d31), C (0xffe9e1cc), C (0xff8a867c),
          C (0xfff2762e), C (0xfff4d35e), C (0xff0a0a0b), C (0xffffb547),
          C (0xff0a0a0b), C (0xff25272b), C (0xffe9e1cc), C (0xff8a867c), C (0xff3b3d42),
          C (0xff3a3b3e), C (0xff09090a), C (0xff2e2f32), C (0xff121314), C (0xfff4f1e8), C (0xff0a0a0b), C (0xffe9e1cc) },
        { "Daylight",
          C (0xffe9e5dc), C (0xfff6f3ec), C (0xffcfc9bb), C (0xff2b2925), C (0xff756f63),
          C (0xffd9531a), C (0xffb88a00), C (0xff1d1e21), C (0xffffb547),
          C (0xfffbfaf6), C (0xffe3ded3), C (0xff2b2925), C (0xff8a8478), C (0xffd8d3c8),
          C (0xff4a4b4f), C (0xff1a1b1d), C (0xff3a3b3e), C (0xff202123), C (0xfff4f1e8), C (0xfffbfaf6), C (0xff2b2925) },
        { "Ocean",
          C (0xff0d1620), C (0xff13202d), C (0xff233648), C (0xffd6e4ee), C (0xff7d93a5),
          C (0xffff7a59), C (0xff5fd8c8), C (0xff071019), C (0xff7fd6ff),
          C (0xff071019), C (0xff17283a), C (0xffd6e4ee), C (0xff7d93a5), C (0xff2a4258),
          C (0xff33465a), C (0xff070d14), C (0xff28394b), C (0xff0e1824), C (0xffe8f4ff), C (0xff071019), C (0xffd6e4ee) },
        { "Neon",
          C (0xff120e1b), C (0xff1b1528), C (0xff342a4a), C (0xffeee6ff), C (0xff9488ad),
          C (0xffff4fa3), C (0xff42e8ff), C (0xff0b0812), C (0xff42e8ff),
          C (0xff0b0812), C (0xff241c36), C (0xffeee6ff), C (0xff9488ad), C (0xff3a2d55),
          C (0xff3d3352), C (0xff0a0710), C (0xff2f2642), C (0xff130f1c), C (0xffffffff), C (0xff0b0812), C (0xffeee6ff) },
        { "Forest",
          C (0xff121611), C (0xff1a2019), C (0xff2e3a2c), C (0xffe3e8d5), C (0xff8b9580),
          C (0xffe8833a), C (0xffc6e06a), C (0xff090c08), C (0xffc6e06a),
          C (0xff090c08), C (0xff202a1e), C (0xffe3e8d5), C (0xff8b9580), C (0xff34432f),
          C (0xff3a4236), C (0xff080a07), C (0xff2c3429), C (0xff121611), C (0xfff1f5e6), C (0xff090c08), C (0xffe3e8d5) },
        { "High Contrast",
          C (0xff000000), C (0xff0b0b0b), C (0xff6a6a6a), C (0xffffffff), C (0xffcfcfcf),
          C (0xffff6a00), C (0xffffe600), C (0xff000000), C (0xffffffff),
          C (0xff000000), C (0xff3a3a3a), C (0xffffffff), C (0xffcfcfcf), C (0xff4a4a4a),
          C (0xff505050), C (0xff000000), C (0xff303030), C (0xff000000), C (0xffffffff), C (0xff000000), C (0xffffffff) },
    };
    return all;
}

inline int skinIndex (const juce::String& name)
{
    for (int i = 0; i < (int) skins().size(); ++i)
        if (skins()[(size_t) i].name == name)
            return i;
    return 0;
}

/** Embedded typefaces, so text renders identically on every OS. */
struct Fonts
{
    juce::Typeface::Ptr regular = juce::Typeface::createSystemTypefaceFor (BinaryData::InterRegular_otf, (size_t) BinaryData::InterRegular_otfSize);
    juce::Typeface::Ptr bold = juce::Typeface::createSystemTypefaceFor (BinaryData::InterBold_otf, (size_t) BinaryData::InterBold_otfSize);
    juce::Typeface::Ptr mono = juce::Typeface::createSystemTypefaceFor (BinaryData::DejaVuSansMonoBold_ttf, (size_t) BinaryData::DejaVuSansMonoBold_ttfSize);

    static Fonts& get() { static Fonts f; return f; }
};

inline juce::Font panelFont (float h, bool bold = true)
{
    return juce::Font (juce::FontOptions (bold ? Fonts::get().bold : Fonts::get().regular).withHeight (h));
}
inline juce::Font monoFont (float h)
{
    return juce::Font (juce::FontOptions (Fonts::get().mono).withHeight (h));
}

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel() { setSkin (skins().front()); }

    const Skin& skin() const noexcept { return sk; }

    void setSkin (const Skin& newSkin)
    {
        sk = newSkin;
        setColour (juce::ResizableWindow::backgroundColourId, sk.bg);
        setColour (juce::Slider::textBoxTextColourId, sk.lcdText);
        setColour (juce::Slider::textBoxBackgroundColourId, sk.lcd);
        setColour (juce::Slider::textBoxOutlineColourId, sk.panelEdge);
        setColour (juce::Slider::textBoxHighlightColourId, sk.cut.withAlpha (0.4f));
        setColour (juce::Label::textColourId, sk.text);
        setColour (juce::TextEditor::textColourId, sk.lcdText);
        setColour (juce::TextEditor::backgroundColourId, sk.lcd);
        setColour (juce::TextEditor::highlightColourId, sk.cut.withAlpha (0.4f));
        setColour (juce::TextEditor::highlightedTextColourId, sk.lcdText);
        setColour (juce::CaretComponent::caretColourId, sk.lcdText);
        setColour (juce::ComboBox::backgroundColourId, sk.lcd);
        setColour (juce::ComboBox::textColourId, sk.lcdText);
        setColour (juce::ComboBox::outlineColourId, sk.panelEdge);
        setColour (juce::ComboBox::arrowColourId, sk.lcdText.withAlpha (0.6f));
        setColour (juce::PopupMenu::backgroundColourId, sk.panel);
        setColour (juce::PopupMenu::textColourId, sk.text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, sk.cut);
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::black);
        setColour (juce::TextButton::buttonColourId, sk.panel);
        setColour (juce::TextButton::buttonOnColourId, sk.cut);
        setColour (juce::TextButton::textColourOffId, sk.buttonText);
        setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        setColour (juce::TooltipWindow::backgroundColourId, sk.lcd);
        setColour (juce::TooltipWindow::textColourId, sk.lcdText);
        setColour (juce::TooltipWindow::outlineColourId, sk.panelEdge);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider& s) override
    {
        using namespace juce;
        const auto area = Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
        const float size = jmin (area.getWidth(), area.getHeight());
        const auto c = area.getCentre();
        const float rScale = size * 0.5f - 1.0f;   // outer printed scale
        const float rSkirt = rScale * 0.70f;       // knurled skirt
        const float rCap = rSkirt * 0.72f;         // flat cap
        const bool enabled = s.isEnabled();

        // printed scale: 11 ticks + 0/5/10 numerals, like an analog panel
        for (int i = 0; i <= 10; ++i)
        {
            const float a = startAngle + (endAngle - startAngle) * (float) i / 10.0f;
            const bool major = (i % 5 == 0);
            const float r1 = rSkirt + rScale * 0.06f, r2 = rSkirt + rScale * (major ? 0.20f : 0.13f);
            g.setColour (sk.text.withAlpha (enabled ? (major ? 0.9f : 0.5f) : 0.2f));
            g.drawLine (c.x + r1 * std::sin (a), c.y - r1 * std::cos (a),
                        c.x + r2 * std::sin (a), c.y - r2 * std::cos (a), major ? 1.6f : 1.0f);
        }

        // value arc (bipolar parameters fill from centre)
        {
            const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
            const float zero = bipolar ? (float) s.valueToProportionOfLength (0.0) : 0.0f;
            const float a0 = startAngle + (endAngle - startAngle) * zero;
            const float a1 = startAngle + (endAngle - startAngle) * pos;
            Path arc;
            const float ra = rSkirt + rScale * 0.02f;
            arc.addCentredArc (c.x, c.y, ra, ra, 0.0f, jmin (a0, a1), jmax (a0, a1), true);
            const auto accent = s.getProperties().getWithDefault ("accent", "cut").toString() == "boost" ? sk.boost : sk.cut;
            // a soft, creamy halo under the crisp arc: wide and faint, then medium
            g.setColour (accent.withAlpha (enabled ? 0.07f : 0.02f));
            g.strokePath (arc, PathStrokeType (11.0f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (accent.withAlpha (enabled ? 0.15f : 0.05f));
            g.strokePath (arc, PathStrokeType (5.5f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (accent.withAlpha (enabled ? 0.95f : 0.25f));
            g.strokePath (arc, PathStrokeType (2.2f, PathStrokeType::curved, PathStrokeType::rounded));
        }

        // drop shadow
        g.setColour (Colours::black.withAlpha (0.55f));
        g.fillEllipse (Rectangle<float> (rSkirt * 2.0f, rSkirt * 2.0f).withCentre (c.translated (0, rSkirt * 0.08f)));

        // knurled skirt
        g.setGradientFill (ColourGradient (sk.knobSkirtTop, c.x, c.y - rSkirt, sk.knobSkirtBottom, c.x, c.y + rSkirt, false));
        g.fillEllipse (Rectangle<float> (rSkirt * 2.0f, rSkirt * 2.0f).withCentre (c));
        // knurling: each groove fades from the rim (deep) towards the cap (dissolving), with a faint
        // highlight beside it that catches a light from the top left: lit, not printed
        const int ridges = 48;
        const float spin = startAngle + (endAngle - startAngle) * pos;
        const float lightAngle = -0.6f; // radians from the top, towards the left
        auto at = [&c] (float r, float ang) { return Point<float> (c.x + r * std::sin (ang), c.y - r * std::cos (ang)); };
        const float rIn = rCap * 1.04f, rOut = rSkirt * 0.97f;
        for (int i = 0; i < ridges; ++i)
        {
            const float a = MathConstants<float>::twoPi * (float) i / (float) ridges + spin;
            const float lit = 0.5f + 0.5f * std::cos (a - lightAngle); // 1 facing the light, 0 away from it
            for (int seg = 0; seg < 3; ++seg) // rim -> cap, fading out
            {
                const float r0 = rOut - (rOut - rIn) * (float) seg / 3.0f, r1 = rOut - (rOut - rIn) * (float) (seg + 1) / 3.0f;
                const float fade = 1.0f - 0.4f * (float) seg;
                // soft grooves, and cream (not white) highlights: a smooth, warm knurl
                g.setColour (Colour (0xff050505).withAlpha ((enabled ? 0.55f : 0.35f) * fade));
                g.drawLine (Line<float> (at (r0, a), at (r1, a)), 0.8f);
                g.setColour (sk.text.withAlpha ((enabled ? 0.17f : 0.06f) * lit * fade));
                const float ah = a + MathConstants<float>::pi / (float) ridges * 0.55f;
                g.drawLine (Line<float> (at (r0, ah), at (r1, ah)), 0.75f);
            }
        }

        // dark cap on the knurled skirt (each skin's own cap colours), lit from the top left
        const auto capTop = sk.knobCapTop, capBottom = sk.knobCapBottom;
        const auto capR = Rectangle<float> (rCap * 2.0f, rCap * 2.0f).withCentre (c);

        // the cap sits on the skirt: a soft shadow around it
        g.setColour (Colours::black.withAlpha (0.35f));
        g.fillEllipse (capR.expanded (rCap * 0.07f).translated (0.0f, rCap * 0.05f));

        g.setGradientFill (ColourGradient (capTop, c.x + rCap * 0.6f * std::sin (lightAngle), c.y - rCap * 0.6f * std::cos (lightAngle),
                                           capBottom, c.x - rCap * 0.8f * std::sin (lightAngle), c.y + rCap * 0.8f * std::cos (lightAngle), false));
        g.fillEllipse (capR);
        // translucent sheen and a soft molded edge
        {
            const auto sheen = Rectangle<float> (rCap * 1.3f, rCap * 0.95f).withCentre (at (rCap * 0.38f, lightAngle));
            g.setGradientFill (ColourGradient (Colours::white.withAlpha (enabled ? 0.09f : 0.03f), sheen.getCentreX(), sheen.getCentreY(),
                                               Colours::white.withAlpha (0.0f), sheen.getRight(), sheen.getBottom(), true));
            g.fillEllipse (sheen);
            g.setGradientFill (ColourGradient (Colours::white.withAlpha (enabled ? 0.18f : 0.05f), c.x + rCap * std::sin (lightAngle), c.y - rCap * std::cos (lightAngle),
                                               Colours::black.withAlpha (0.35f), c.x - rCap * std::sin (lightAngle), c.y + rCap * std::cos (lightAngle), false));
            g.drawEllipse (capR.reduced (0.6f), 1.2f);
        }

        // pointer: a light grey line from the centre to the rim, solid at the tip and fading
        // towards the centre, over a faint glow
        const float a = spin;
        const float pw = jmax (2.0f, size * 0.035f);
        const Point<float> pCentre = at (rCap * 0.18f, a), pRim = at (rSkirt * 0.96f, a);
        const auto grey = enabled ? Colour (0xffc8c8c6) : sk.dim;
        Path stripe;
        stripe.startNewSubPath (pCentre);
        stripe.lineTo (pRim);
        g.setColour (grey.withAlpha (enabled ? 0.10f : 0.04f));
        g.strokePath (stripe, PathStrokeType (pw * 2.6f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setGradientFill (ColourGradient (grey.withAlpha (enabled ? 0.95f : 0.5f), pRim.x, pRim.y, grey.withAlpha (enabled ? 0.18f : 0.08f), pCentre.x, pCentre.y, false));
        g.strokePath (stripe, PathStrokeType (pw, PathStrokeType::curved, PathStrokeType::rounded));
    }

    juce::Label* createSliderTextBox (juce::Slider& s) override
    {
        auto* l = LookAndFeel_V4::createSliderTextBox (s);
        l->setFont (monoFont (14.0f));
        l->setJustificationType (juce::Justification::centred);
        l->setColour (juce::Label::backgroundColourId, sk.lcd);
        l->setColour (juce::Label::outlineColourId, sk.panelEdge);
        l->setColour (juce::Label::textColourId, sk.lcdText);
        return l;
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        const bool on = b.getToggleState();
        auto accent = b.findColour (juce::TextButton::buttonOnColourId);
        g.setColour (on ? accent : (over ? sk.panelEdge : sk.button));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (on ? accent.brighter (0.3f) : sk.panelEdge.brighter (down ? 0.4f : 0.15f));
        g.drawRoundedRectangle (r, 3.0f, 1.0f);
    }

    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return panelFont (juce::jmin (13.0f, (float) h * 0.55f)); }

    juce::Font getComboBoxFont (juce::ComboBox&) override { return monoFont (13.0f); }
    juce::Font getPopupMenuFont() override { return panelFont (14.0f, false); }
    juce::Font getLabelFont (juce::Label& l) override { return l.getFont(); }

    juce::Typeface::Ptr getTypefaceForFont (const juce::Font& f) override
    {
        // default UI text (popups, tooltips) also uses the embedded face
        if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
            return f.isBold() ? Fonts::get().bold : Fonts::get().regular;
        return LookAndFeel_V4::getTypefaceForFont (f);
    }

private:
    Skin sk;
};

/** The skin of the LookAndFeel a component is drawn with. */
inline const Skin& skinOf (const juce::Component& c)
{
    if (auto* l = dynamic_cast<const LookAndFeel*> (&c.getLookAndFeel()))
        return l->skin();
    return skins().front();
}
} // namespace ui

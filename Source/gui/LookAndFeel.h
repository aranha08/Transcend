// Transcend - dark minimal look with knobs inspired by vintage analog synth panels:
// knurled black skirt, flat cap, white pointer line, printed 0-10 scale, and
// high-contrast amber "LCD" value readouts.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>

namespace ui
{
namespace col
{
const juce::Colour bg        { 0xff121315 };
const juce::Colour panel     { 0xff1a1b1e };
const juce::Colour panelEdge { 0xff2c2d31 };
const juce::Colour grid      { 0xff25272b };
const juce::Colour text      { 0xffe9e1cc }; // panel-print cream
const juce::Colour dim       { 0xff8a867c };
const juce::Colour cut       { 0xfff2762e }; // orange: attenuation
const juce::Colour boost     { 0xfff4d35e }; // warm yellow: emphasis
const juce::Colour lcd       { 0xff0a0a0b };
const juce::Colour lcdText   { 0xffffb547 };
} // namespace col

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
    LookAndFeel()
    {
        setColour (juce::ResizableWindow::backgroundColourId, col::bg);
        setColour (juce::Slider::textBoxTextColourId, col::lcdText);
        setColour (juce::Slider::textBoxBackgroundColourId, col::lcd);
        setColour (juce::Slider::textBoxOutlineColourId, col::panelEdge);
        setColour (juce::Slider::textBoxHighlightColourId, col::cut.withAlpha (0.4f));
        setColour (juce::Label::textColourId, col::text);
        setColour (juce::TextEditor::textColourId, col::lcdText);
        setColour (juce::TextEditor::backgroundColourId, col::lcd);
        setColour (juce::TextEditor::highlightColourId, col::cut.withAlpha (0.4f));
        setColour (juce::CaretComponent::caretColourId, col::lcdText);
        setColour (juce::ComboBox::backgroundColourId, col::lcd);
        setColour (juce::ComboBox::textColourId, col::lcdText);
        setColour (juce::ComboBox::outlineColourId, col::panelEdge);
        setColour (juce::ComboBox::arrowColourId, col::dim);
        setColour (juce::PopupMenu::backgroundColourId, col::panel);
        setColour (juce::PopupMenu::textColourId, col::text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, col::cut);
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::black);
        setColour (juce::TextButton::buttonColourId, col::panel);
        setColour (juce::TextButton::buttonOnColourId, col::cut);
        setColour (juce::TextButton::textColourOffId, col::text);
        setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        setColour (juce::TooltipWindow::backgroundColourId, col::lcd);
        setColour (juce::TooltipWindow::textColourId, col::text);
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
            g.setColour (col::text.withAlpha (enabled ? (major ? 0.9f : 0.5f) : 0.2f));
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
            const auto accent = s.getProperties().getWithDefault ("accent", "cut").toString() == "boost" ? col::boost : col::cut;
            g.setColour (accent.withAlpha (enabled ? 0.95f : 0.25f));
            g.strokePath (arc, PathStrokeType (2.2f, PathStrokeType::curved, PathStrokeType::rounded));
        }

        // drop shadow
        g.setColour (Colours::black.withAlpha (0.55f));
        g.fillEllipse (Rectangle<float> (rSkirt * 2.0f, rSkirt * 2.0f).withCentre (c.translated (0, rSkirt * 0.08f)));

        // knurled skirt
        g.setGradientFill (ColourGradient (Colour (0xff3a3b3e), c.x, c.y - rSkirt, Colour (0xff09090a), c.x, c.y + rSkirt, false));
        g.fillEllipse (Rectangle<float> (rSkirt * 2.0f, rSkirt * 2.0f).withCentre (c));
        g.setColour (Colour (0xff050505).withAlpha (0.8f));
        const int ridges = 36;
        for (int i = 0; i < ridges; ++i)
        {
            const float a = MathConstants<float>::twoPi * (float) i / (float) ridges + (startAngle + (endAngle - startAngle) * pos);
            g.drawLine (c.x + rCap * 1.02f * std::sin (a), c.y - rCap * 1.02f * std::cos (a),
                        c.x + rSkirt * 0.98f * std::sin (a), c.y - rSkirt * 0.98f * std::cos (a), 1.0f);
        }

        // flat cap with a soft top light
        g.setGradientFill (ColourGradient (Colour (0xff2e2f32), c.x, c.y - rCap, Colour (0xff121314), c.x, c.y + rCap, false));
        g.fillEllipse (Rectangle<float> (rCap * 2.0f, rCap * 2.0f).withCentre (c));
        g.setColour (Colours::white.withAlpha (0.07f));
        g.drawEllipse (Rectangle<float> (rCap * 2.0f, rCap * 2.0f).withCentre (c).reduced (0.5f), 1.0f);

        // pointer line: printed white stripe running from the cap to the skirt edge
        const float a = startAngle + (endAngle - startAngle) * pos;
        const Point<float> p1 (c.x + rCap * 0.25f * std::sin (a), c.y - rCap * 0.25f * std::cos (a));
        const Point<float> p2 (c.x + rSkirt * 0.96f * std::sin (a), c.y - rSkirt * 0.96f * std::cos (a));
        g.setColour (enabled ? Colour (0xfff4f1e8) : col::dim);
        g.drawLine (Line<float> (p1, p2), jmax (2.0f, size * 0.035f));
    }

    juce::Label* createSliderTextBox (juce::Slider& s) override
    {
        auto* l = LookAndFeel_V4::createSliderTextBox (s);
        l->setFont (monoFont (14.0f));
        l->setJustificationType (juce::Justification::centred);
        l->setColour (juce::Label::backgroundColourId, col::lcd);
        l->setColour (juce::Label::outlineColourId, col::panelEdge);
        l->setColour (juce::Label::textColourId, col::lcdText);
        return l;
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        const bool on = b.getToggleState();
        auto accent = b.findColour (juce::TextButton::buttonOnColourId);
        g.setColour (on ? accent : (over ? col::panelEdge : col::lcd));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (on ? accent.brighter (0.3f) : col::panelEdge.brighter (down ? 0.4f : 0.15f));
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
};
} // namespace ui

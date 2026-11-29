#include "HelpOverlay.h"
#include "Ink.h"

using namespace Theme;

HelpOverlay::HelpOverlay (juce::Component& h) : host (h)
{
    setWantsKeyboardFocus (true);
    setVisible (false);
}

void HelpOverlay::setActive (bool a)
{
    active = a;
    text.clear();
    target = {};
    setVisible (a);
    if (a)
    {
        toFront (false);
        if (isShowing())
            grabKeyboardFocus();
    }
    else if (onClosed != nullptr)
    {
        onClosed();
    }
    repaint();
}

juce::Component* HelpOverlay::deepestAt (juce::Component& parent, juce::Point<int> p)
{
    // topmost first; a component that ignores clicks on itself can still have children that take them
    for (int i = parent.getNumChildComponents(); --i >= 0;)
    {
        auto* c = parent.getChildComponent (i);
        if (c == this || ! c->isVisible())
            continue;
        const auto local = c->getLocalPoint (&host, p);
        if (! c->getLocalBounds().contains (local))
            continue;
        if (auto* deeper = deepestAt (*c, p))
            return deeper;
        bool self = true, children = true;
        c->getInterceptsMouseClicks (self, children);
        // a picture that ignores clicks can still explain itself
        auto* tip = dynamic_cast<juce::TooltipClient*> (c);
        if (self || (tip != nullptr && tip->getTooltip().isNotEmpty()))
            return c;
    }
    return nullptr;
}

juce::String HelpOverlay::showHelpAt (juce::Point<int> p)
{
    text.clear();
    target = {};
    auto* hit = deepestAt (host, p);
    if (hit == nullptr)
        return {};
    for (auto* c = hit; c != nullptr && c != &host; c = c->getParentComponent())
    {
        if (auto* byPoint = dynamic_cast<HelpAtPoint*> (c))
        {
            auto [tip, area] = byPoint->getHelpAt (c->getLocalPoint (&host, p));
            if (tip.isNotEmpty())
            {
                text = tip;
                target = host.getLocalArea (c, area);
                break;
            }
        }
        if (auto* client = dynamic_cast<juce::TooltipClient*> (c))
            if (const auto tip = client->getTooltip(); tip.isNotEmpty())
            {
                text = tip;
                target = host.getLocalArea (c, c->getLocalBounds());
                break;
            }
    }
    if (text.isEmpty())
    {
        text = "No help for this one - tap a knob, a switch, a picture or a page's title";
        target = host.getLocalArea (hit, hit->getLocalBounds());
    }
    repaint();
    return text;
}

void HelpOverlay::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.getEventRelativeTo (&host).getPosition();
    auto* hit = deepestAt (host, p);
    // the "?" itself, or nothing but the wall: leave help mode
    for (auto* c = hit; c != nullptr && c != &host; c = c->getParentComponent())
        if (c->getComponentID() == toggleButtonID)
        {
            setActive (false);
            return;
        }
    if (hit == nullptr)
    {
        setActive (false);
        return;
    }
    showHelpAt (p);
}

bool HelpOverlay::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        setActive (false);
        return true;
    }
    return false;
}

void HelpOverlay::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.18f));

    // the banner: what this mode is and how to leave it
    {
        const juce::String banner ("HELP  -  tap anything to see what it does.  ? or Esc to leave");
        g.setFont (font (13.0f, true));
        const float w = (float) juce::GlyphArrangement::getStringWidthInt (font (13.0f, true), banner) + 32.0f;
        const auto r = juce::Rectangle<float> (w, 26.0f).withCentre ({ (float) getWidth() * 0.5f, (float) getHeight() - 18.0f });
        g.setColour (Ink::ink);
        g.fillRoundedRectangle (r.translated (3.0f, 4.0f), 6.0f);
        g.setGradientFill (Ink::honey (r));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (Ink::ink);
        g.drawRoundedRectangle (r, 6.0f, 2.0f);
        g.drawText (banner, r, juce::Justification::centred, false);
    }

    if (text.isEmpty())
        return;
    const auto t = target.toFloat();
    g.setColour (Colours::accentBright.withAlpha (0.25f));
    g.drawRoundedRectangle (t.expanded (4.0f), 8.0f, 5.0f);
    g.setColour (Colours::accentBright);
    g.drawRoundedRectangle (t.expanded (2.0f), 7.0f, 1.6f);

    // the bubble: under the control when there is room, else over it; kept inside the window
    const auto f = font (14.0f);
    juce::AttributedString as;
    as.append (text, f, Colours::text);
    as.setWordWrap (juce::AttributedString::byWord);
    const float w = juce::jmin (420.0f, (float) getWidth() - 24.0f);
    juce::TextLayout layout;
    layout.createLayout (as, w - 24.0f);
    const float h = layout.getHeight() + 18.0f;
    float y = t.getBottom() + 10.0f;
    if (y + h > (float) getHeight() - 36.0f)
        y = t.getY() - 10.0f - h;
    y = juce::jlimit (8.0f, juce::jmax (8.0f, (float) getHeight() - h - 36.0f), y);
    const float x = juce::jlimit (12.0f, (float) getWidth() - 12.0f - w, t.getCentreX() - w * 0.5f);
    const auto bubble = juce::Rectangle<float> (x, y, w, h);
    // a comic caption box: bone paper, black ink, a hard shadow
    g.setColour (Ink::ink);
    g.fillRoundedRectangle (bubble.translated (4.0f, 5.0f), 4.0f);
    g.setColour (Ink::bone);
    g.fillRoundedRectangle (bubble, 4.0f);
    g.setColour (Ink::ink);
    g.drawRoundedRectangle (bubble, 4.0f, 2.4f);
    juce::AttributedString dark;
    dark.append (text, font (14.0f, true), juce::Colour (0xff1a0d02));
    dark.setWordWrap (juce::AttributedString::byWord);
    juce::TextLayout darkLayout;
    darkLayout.createLayout (dark, w - 24.0f);
    darkLayout.draw (g, bubble.reduced (12.0f, 9.0f));
}

/*
  ==============================================================================

    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <https://www.gnu.org/licenses/>.

  ==============================================================================
*/

#include "TabComponent.h"
#include "ThemeManager.h"
#include "UIConstants.h"
#include "../Audio/AudioFileManager.h"

namespace
{
    /** Middle-truncate @p text to fit @p maxWidth in @p font, keeping the
        file extension visible (e.g. "my_very_long_...name.wav"). Returns the
        original string when it already fits. */
    juce::String truncatePreservingExtension(const juce::String& text,
                                             const juce::Font& font,
                                             float maxWidth)
    {
        if (juce::GlyphArrangement::getStringWidth(font, text) <= maxWidth)
            return text;

        // Plain ASCII so the glyph renders in every typeface (a Unicode "…"
        // showed up as a tofu box for some users / remote sessions).
        const juce::String ellipsis("...");
        const int dot = text.lastIndexOfChar('.');
        const juce::String ext = (dot > 0) ? text.substring(dot) : juce::String();
        juce::String stem = (dot > 0) ? text.substring(0, dot) : text;

        // Shrink the stem from its tail until stem + … + ext fits.
        while (stem.isNotEmpty()
               && juce::GlyphArrangement::getStringWidth(font, stem + ellipsis + ext) > maxWidth)
        {
            stem = stem.dropLastCharacters(1);
        }

        return stem + ellipsis + ext;
    }
}

//==============================================================================
// TabButton Implementation

TabButton::TabButton(Document* document, int index)
    : m_document(document)
    , m_index(index)
    , m_isSelected(false)
    , m_isHovering(false)
    , m_isHoveringClose(false)
    , m_listener(nullptr)
{
    setSize(TabComponent::kPanelWidth, kRowHeight);
    if (document != nullptr && document->hasFile())
        setTooltip(document->getFile().getFullPathName());
}

void TabButton::updateDocument(Document* document)
{
    m_document = document;
    setTooltip(document != nullptr && document->hasFile() ? document->getFile().getFullPathName()
                                                          : juce::String());
    repaint();
}

void TabButton::setSelected(bool selected)
{
    if (m_isSelected != selected)
    {
        m_isSelected = selected;
        repaint();
    }
}

void TabButton::paint(juce::Graphics& g)
{
    if (!m_document)
        return;

    const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();

    // Row background: the current file brighter, a hint on hover.
    if (m_isSelected)
        g.fillAll(theme.panel.brighter(0.08f));
    else if (m_isHovering)
        g.fillAll(theme.panel.brighter(0.04f));

    // Current file: accent bar on the left edge.
    if (m_isSelected)
    {
        g.setColour(theme.accent);
        g.fillRect(0, 0, 3, getHeight());
    }

    juce::String filename = m_document->getFilename();
    if (filename.isEmpty())
        filename = "Untitled";
    if (m_document->isModified())
        filename = "*" + filename;

    // Text, leaving room for the close button.
    auto textBounds = getLocalBounds().reduced(kPadding + 4, 0);
    textBounds.removeFromRight(kCloseButtonSize + 2);

    g.setColour(m_isSelected ? theme.text : theme.textMuted);
    const juce::Font rowFont = sampleworks::ui::bodyFont();
    g.setFont(rowFont);
    const juce::String shownName = truncatePreservingExtension(
        filename, rowFont, static_cast<float>(textBounds.getWidth()));
    g.drawFittedText(shownName, textBounds, juce::Justification::centredLeft, 1);

    // Close button: shown on the current row and on hover, to keep the list quiet.
    if (m_isSelected || m_isHovering)
    {
        if (m_isHoveringClose)
        {
            g.setColour(theme.border.brighter(0.15f));
            g.fillRoundedRectangle(m_closeBounds.toFloat(), 3.0f);
        }
        g.setColour(m_isHoveringClose ? theme.text : theme.textMuted);
        const float halfSize = 4.0f;
        const float cx = static_cast<float>(m_closeBounds.getCentreX());
        const float cy = static_cast<float>(m_closeBounds.getCentreY());
        g.drawLine(cx - halfSize, cy - halfSize, cx + halfSize, cy + halfSize, 1.5f);
        g.drawLine(cx - halfSize, cy + halfSize, cx + halfSize, cy - halfSize, 1.5f);
    }
}

void TabButton::resized()
{
    // Update close button bounds
    m_closeBounds = juce::Rectangle<int>(getWidth() - kCloseButtonSize - kPadding,
                                          (getHeight() - kCloseButtonSize) / 2,
                                          kCloseButtonSize, kCloseButtonSize);
}

void TabButton::mouseDown(const juce::MouseEvent& event)
{
    if (event.mods.isRightButtonDown())
    {
        if (m_listener)
            m_listener->tabRightClicked(this, event);
    }
    else if (m_closeBounds.contains(event.getPosition()))
    {
        if (m_listener)
            m_listener->tabCloseClicked(this);
    }
    else
    {
        if (m_listener)
            m_listener->tabClicked(this);
    }
}

void TabButton::mouseEnter(const juce::MouseEvent& /*event*/)
{
    m_isHovering = true;
    repaint();
}

void TabButton::mouseMove(const juce::MouseEvent& event)
{
    const bool overClose = m_closeBounds.contains(event.getPosition());
    if (overClose != m_isHoveringClose)
    {
        m_isHoveringClose = overClose;
        repaint();
    }
}

void TabButton::mouseExit(const juce::MouseEvent& /*event*/)
{
    m_isHovering = false;
    m_isHoveringClose = false;
    repaint();
}

//==============================================================================
// TabComponent Implementation

TabComponent::TabComponent(DocumentManager& documentManager)
    : m_documentManager(documentManager)
    , m_scrollBar(true) // Vertical scroll bar
    , m_needsScrollBar(false)
    , m_scrollOffset(0)
{
    m_documentManager.addListener(this);
    sampleworks::ThemeManager::getInstance().addChangeListener(this);

    addAndMakeVisible(m_scrollBar);
    m_scrollBar.addListener(this);
    m_scrollBar.setAutoHide(false);
    m_scrollBar.setVisible(false);

    rebuildTabs();
}

TabComponent::~TabComponent()
{
    m_documentManager.removeListener(this);
    sampleworks::ThemeManager::getInstance().removeChangeListener(this);
}

void TabComponent::paint(juce::Graphics& g)
{
    const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();

    g.fillAll(theme.panel);

    // Header
    g.setColour(theme.textMuted);
    g.setFont(sampleworks::ui::smallFont());
    g.drawText("FILES", juce::Rectangle<int>(12, 0, getWidth() - 24, kHeaderHeight),
               juce::Justification::centredLeft, false);

    // Divider from the editor on the right.
    g.setColour(theme.border);
    g.drawLine(static_cast<float>(getWidth()) - 0.5f, 0.0f,
               static_cast<float>(getWidth()) - 0.5f, static_cast<float>(getHeight()), 1.0f);
}

void TabComponent::changeListenerCallback(juce::ChangeBroadcaster* source)
{
    if (source == &sampleworks::ThemeManager::getInstance())
    {
        for (auto* tab : m_tabs)
            if (tab != nullptr) tab->repaint();
        repaint();
    }
}

void TabComponent::resized()
{
    updateScrollBar();

    // One full-width row per file, stacked below the header.
    const int rowWidth = getWidth() - 1 - (m_needsScrollBar ? kScrollBarWidth : 0);
    int y = kHeaderHeight - m_scrollOffset;
    for (auto* tab : m_tabs)
    {
        tab->setBounds(0, y, rowWidth, TabButton::kRowHeight);
        y += TabButton::kRowHeight;
    }

    if (m_needsScrollBar)
        m_scrollBar.setBounds(getWidth() - 1 - kScrollBarWidth, kHeaderHeight,
                              kScrollBarWidth, getListHeight());
}

void TabComponent::mouseWheelMove(const juce::MouseEvent& /*event*/, const juce::MouseWheelDetails& wheel)
{
    if (m_needsScrollBar)
        m_scrollBar.setCurrentRangeStart(m_scrollBar.getCurrentRangeStart() - wheel.deltaY * 120.0);
}

void TabComponent::currentDocumentChanged(Document* newDocument)
{
    // Update selected state on all tabs
    for (int i = 0; i < m_tabs.size(); ++i)
    {
        auto* tab = m_tabs[i];
        tab->setSelected(tab->getDocument() == newDocument);
    }

    ensureCurrentTabVisible();
    repaint();
}

void TabComponent::documentAdded(Document* document, int index)
{
    // Create new tab
    auto* tab = new TabButton(document, index);
    tab->setListener(this);
    m_tabs.insert(index, tab);
    addAndMakeVisible(tab);

    // Update indices of subsequent tabs
    for (int i = index + 1; i < m_tabs.size(); ++i)
    {
        m_tabs[i]->setIndex(i);
    }

    updateScrollBar();
    resized();
}

void TabComponent::documentRemoved(Document* document, int /*index*/)
{
    // Find and remove the tab
    for (int i = 0; i < m_tabs.size(); ++i)
    {
        if (m_tabs[i]->getDocument() == document)
        {
            m_tabs.remove(i);
            break;
        }
    }

    // Update indices of remaining tabs
    for (int i = 0; i < m_tabs.size(); ++i)
    {
        m_tabs[i]->setIndex(i);
    }

    updateScrollBar();
    resized();
}

void TabComponent::tabClicked(TabButton* tab)
{
    m_documentManager.setCurrentDocumentIndex(tab->getIndex());
}

void TabComponent::tabCloseClicked(TabButton* tab)
{
    if (onCloseRequested)
        onCloseRequested(tab->getDocument());
}

void TabComponent::tabRightClicked(TabButton* tab, const juce::MouseEvent& event)
{
    showTabContextMenu(tab, event.getScreenPosition());
}

void TabComponent::scrollBarMoved(juce::ScrollBar* /*scrollBar*/, double newRangeStart)
{
    m_scrollOffset = static_cast<int>(newRangeStart);
    resized();
}

void TabComponent::updateTabs()
{
    for (int i = 0; i < m_tabs.size(); ++i)
    {
        Document* doc = m_documentManager.getDocument(i);
        if (doc)
        {
            m_tabs[i]->updateDocument(doc);
            m_tabs[i]->setSelected(i == m_documentManager.getCurrentDocumentIndex());
        }
    }
}

void TabComponent::rebuildTabs()
{
    m_tabs.clear();

    for (int i = 0; i < m_documentManager.getNumDocuments(); ++i)
    {
        Document* doc = m_documentManager.getDocument(i);
        if (doc)
        {
            auto* tab = new TabButton(doc, i);
            tab->setListener(this);
            tab->setSelected(i == m_documentManager.getCurrentDocumentIndex());
            m_tabs.add(tab);
            addAndMakeVisible(tab);
        }
    }

    updateScrollBar();
    resized();
}

void TabComponent::updateScrollBar()
{
    const int totalHeight = getTotalTabHeight();
    const int available = getListHeight();

    m_needsScrollBar = totalHeight > available;
    m_scrollBar.setVisible(m_needsScrollBar);

    if (m_needsScrollBar)
    {
        m_scrollOffset = juce::jlimit(0, totalHeight - available, m_scrollOffset);
        m_scrollBar.setRangeLimits(0.0, static_cast<double>(totalHeight));
        m_scrollBar.setCurrentRange(static_cast<double>(m_scrollOffset),
                                    static_cast<double>(available), juce::dontSendNotification);
    }
    else
    {
        m_scrollOffset = 0;
    }
}

void TabComponent::showTabContextMenu(TabButton* tab, juce::Point<int> screenPosition)
{
    juce::PopupMenu menu;

    menu.addItem(1, "Close");
    menu.addItem(2, "Close Others");
    menu.addItem(3, "Close All");
    menu.addSeparator();

    // Platform-specific file manager
    #if JUCE_MAC
        menu.addItem(4, "Reveal in Finder");
    #elif JUCE_WINDOWS
        menu.addItem(4, "Show in Explorer");
    #else
        menu.addItem(4, "Show in File Manager");
    #endif

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(juce::Rectangle<int>(screenPosition.x, screenPosition.y, 1, 1)),
                      [this, tab](int result)
                      {
                          if (result == 1) // Close
                          {
                              tabCloseClicked(tab);
                          }
                          else if (result == 2 || result == 3) // Close Others / Close All
                          {
                              // Snapshot first (closing mutates m_tabs); a Cancel
                              // at any prompt stops the rest.
                              Document* keep = (result == 2) ? tab->getDocument() : nullptr;
                              juce::Array<Document*> toClose;
                              for (auto* t : m_tabs)
                                  if (t->getDocument() != keep)
                                      toClose.add(t->getDocument());

                              for (auto* doc : toClose)
                                  if (!onCloseRequested || !onCloseRequested(doc))
                                      break;
                          }
                          else if (result == 4) // Reveal in file manager
                          {
                              Document* doc = tab->getDocument();
                              if (doc && doc->hasFile())
                              {
                                  doc->getFile().revealToUser();
                              }
                          }
                      });
}

int TabComponent::getTotalTabHeight() const
{
    return m_tabs.size() * TabButton::kRowHeight;
}

int TabComponent::getListHeight() const
{
    return juce::jmax(0, getHeight() - kHeaderHeight);
}

void TabComponent::ensureCurrentTabVisible()
{
    if (!m_needsScrollBar)
        return;

    const int currentIndex = m_documentManager.getCurrentDocumentIndex();
    if (currentIndex < 0 || currentIndex >= m_tabs.size())
        return;

    const int top = currentIndex * TabButton::kRowHeight;
    const int bottom = top + TabButton::kRowHeight;
    const int view = getListHeight();

    if (top < m_scrollOffset)
        m_scrollBar.setCurrentRangeStart(static_cast<double>(top));
    else if (bottom > m_scrollOffset + view)
        m_scrollBar.setCurrentRangeStart(static_cast<double>(bottom - view));
}

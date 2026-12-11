/*
  ==============================================================================

    ClosableDialogWindow.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace sampleworks
{

/**
 * A juce::DialogWindow whose title-bar close button and Esc key close it.
 * The plain DialogWindow does nothing when its close button is clicked (it
 * expects a subclass to handle it), and Esc only hid it while it stayed modal.
 *
 * By default closing ends the modal state with result 0 (like Cancel); set
 * onClose to do something else first (e.g. stop a preview).
 */
class ClosableDialogWindow : public juce::DialogWindow
{
public:
    using juce::DialogWindow::DialogWindow;

    std::function<void()> onClose;

    void closeButtonPressed() override
    {
        if (onClose)
            onClose();
        else
            exitModalState(0);
    }

    bool escapeKeyPressed() override
    {
        closeButtonPressed();
        return true;
    }
};

} // namespace sampleworks

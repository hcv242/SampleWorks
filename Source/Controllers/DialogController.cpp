/*
  ==============================================================================

    DialogController.cpp
    Copyright (C) 2025 ZQ SFX

  ==============================================================================
*/

#include "DialogController.h"

#include "../UI/KeyboardCheatSheetDialog.h"
#include "../Batch/BatchProcessorDialog.h"

void DialogController::showAboutDialog(juce::Component* parent)
{
    const juce::String aboutText =
        "SampleWorks - audio editor for samples\n"
        "Version " + juce::JUCEApplication::getInstance()->getApplicationVersion() + "\n\n"
        "Copyright (C) 2026 hcv242\n"
        "Based on WaveEdit, Copyright (C) 2025-2026 ZQ SFX\n"
        "(github.com/themightyzq/WaveEdit)\n\n"
        "Licensed under the GNU GPL v3\n\n"
        "Built with JUCE " + juce::String(JUCE_MAJOR_VERSION) + "."
        + juce::String(JUCE_MINOR_VERSION) + "."
        + juce::String(JUCE_BUILDNUMBER);

    juce::AlertWindow::showMessageBox(juce::AlertWindow::InfoIcon,
                                      "About SampleWorks",
                                      aboutText,
                                      "OK",
                                      parent);
}

void DialogController::showKeyboardShortcutsDialog(juce::Component* parent,
                                                   KeymapManager& keymapManager,
                                                   juce::ApplicationCommandManager& commandManager)
{
    KeyboardCheatSheetDialog::showDialog(parent, keymapManager, commandManager);
}

void DialogController::showBatchProcessorDialog()
{
    sampleworks::BatchProcessorDialog::showDialog();
}

#pragma once

#include "ui/ShellModel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace bb
{

// Trilho de modos à esquerda do Studio (76px): um botão por modo + engrenagem no fim.
class ModeRail : public juce::Component
{
public:
    static constexpr int width = 76;

    ModeRail();
    ~ModeRail() override;

    void setActiveMode (Mode);

    std::function<void (Mode)> onModeSelected;
    std::function<void()> onSettings;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class RailButton;

    std::vector<std::unique_ptr<RailButton>> modeButtons;
    std::unique_ptr<RailButton> settingsButton;
    Mode active = Mode::instrumentos;
};

} // namespace bb

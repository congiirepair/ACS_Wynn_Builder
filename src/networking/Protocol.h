#pragma once
#include <QStringList>

enum class CommandCompletionSignal {
    RequiredPrompt, // Towers must acknowledge each command at the selected node
    QuietOnly,      // quiet window only
    Prompt,         // quiet window OR the controller prompt reappearing
    Question        // quiet window OR a "(y/n)" confirmation question
};
// AOS can redraw the final # at the terminal margin, leaving "# #" in
// the SSH stream. Keep the node separate from any quoted profile name.
struct TowersPrompt {
    QString node;
    bool pending = false;
};

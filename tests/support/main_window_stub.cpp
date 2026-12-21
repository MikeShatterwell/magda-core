// magda_tests compiles MenuManager.cpp, whose Samurai panel opens a take in the main window.
// The window is not part of the test binary; no test reaches this call.
#include "../../magda/daw/ui/windows/MainWindow.hpp"

namespace magda {
void MainWindow::openProjectFile(const juce::File&) {}
}  // namespace magda

#pragma once

struct DeploymentOptions {
    bool sendInitialEnter = false;
    bool useCiscoShellLogin = false;
    bool testOnly = false;
    bool keyboardInteractive = false;
};

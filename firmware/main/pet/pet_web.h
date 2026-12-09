// Phone settings page served by the pet over the home Wi-Fi: http://deskbot.local
// (no app store needed). LAN only, no authentication: anyone on the same network can use it.
#pragma once

namespace pet {

class PetController;

class PetWeb {
public:
    // Starts the HTTP server and mDNS once; safe to call repeatedly.
    void Start(PetController* controller);
    // Stops the server and mDNS (e.g. before xiaozhi's Wi-Fi setup portal needs port 80).
    void Stop();
    bool running() const { return server_ != nullptr; }

private:
    void* server_ = nullptr;
};

}  // namespace pet

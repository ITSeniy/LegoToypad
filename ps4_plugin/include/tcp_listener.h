#pragma once

#include <stdint.h>

namespace LegoToypadPS4 {

constexpr uint16_t kDefaultListenerPort = 9191;

// Starts the background TCP listener thread on 0.0.0.0:<port>
// speaking the LegoToypad wire protocol v2 (LOAD / REMOVE / MOVE / GET_LED).
bool StartTcpListener(uint16_t port);

// Stops the listener thread and closes the listening socket.
void StopTcpListener();

} // namespace LegoToypadPS4

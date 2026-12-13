#pragma once
#include "transport/TransportManager.h"
#include "transport/bluetooth/BluetoothTransport.h"
#include "transport/lan/LanTransport.h"
#include "transport/internet/RelayTransport.h"
#include <stdexcept>

namespace ec {
// Trusted, compiled-in adapters. No external executable plugins or dynamic ABI.
// Declaration order: manager outlives adapters; caller stops it before destruction.
struct BuiltinTransports {
    TransportManager manager;
    BluetoothTransport bluetooth;
    LanTransport lan;
    RelayTransport relay;
    BuiltinTransports() {
        if (!manager.addTransport(&bluetooth) || !manager.addTransport(&lan) ||
            !manager.addTransport(&relay)) throw std::logic_error("transport registration failed");
    }
};
}

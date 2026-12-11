// SPDX-FileCopyrightText: (c) 2026 SparkFun Electronics
// SPDX-License-Identifier: AGPL-3.0-or-later

// EthernetAndWiFi brings up the wired Ethernet and WiFi interfaces at the same
// time, looks up a host name, and pings that host.
//
// This needs a Teensy 4.1 with the CYW4343W WiFi shield, and the
// `ARDUINO_TEENSY41_CYW4343W` macro defined to `1`. Set your network's SSID
// and passphrase below or with build flags.
//
// This file is part of the QNEthernet library.

#include <QNEthernet.h>

using namespace qindesign::network;

#if !defined(QNETHERNET_INTERNAL_WIFI_DRIVER_OPS)
#error "Define ARDUINO_TEENSY41_CYW4343W=1 to compile in WiFi"
#endif

// for our ping address
constexpr char kHostname[]{"pjrc.com"};
IPAddress pingAddrEth = INADDR_NONE;
IPAddress pingAddrWiFi = INADDR_NONE;

// --------------------------------------------------------------------------
//  Configuration
// --------------------------------------------------------------------------

// Set these here or with build flags, for example: -DWIFI_SSID=\"mySSID\"
#ifndef WIFI_SSID
#define WIFI_SSID "yourSSID"
#endif
#ifndef WIFI_PASSPHRASE
#define WIFI_PASSPHRASE "yourPassphrase" // Empty for an open network
#endif

constexpr uint32_t kDHCPTimeout = 15000; // 15 seconds

constexpr unsigned long kPingInterval = 2000; // 2 seconds

// --------------------------------------------------------------------------
//  Main Program
// --------------------------------------------------------------------------

// Prints an interface's address settings.
static void printAddresses(const char *name, const char *ifName, const IPAddress &ip, const IPAddress &gw)
{
    printf("[%s] %s: IP=%u.%u.%u.%u gateway=%u.%u.%u.%u\r\n", name, ifName, ip[0], ip[1], ip[2], ip[3], gw[0], gw[1],
           gw[2], gw[3]);
}

// Prints the result of pinging a host, given the ping time.
static void printPing(const char *name, const char *host, const IPAddress &gw, long t)
{
    if (t >= 0)
    {
        printf("[%s] Ping %s (%u.%u.%u.%u): %ld ms\r\n", name, host, gw[0], gw[1], gw[2], gw[3], t);
    }
    else
    {
        printf("[%s] Ping %s (%u.%u.%u.%u): failed\r\n", name, host, gw[0], gw[1], gw[2], gw[3]);
    }
}

// Resolves kHostname into addr if the interface has an address and addr isn't
// known yet. DNS servers are shared by all interfaces.
static void resolveHost(const char *name, const IPAddress &localIP, IPAddress &addr)
{
    if ((localIP == INADDR_NONE) || (addr != INADDR_NONE))
    {
        return;
    }
    if (!Ethernet.hostByName(kHostname, addr))
    {
        printf("[%s] Failed to look up host (%s)\r\n", name, kHostname);
    }
    else
    {
        printf("[%s] Successfully resolved host (%s) to %u.%u.%u.%u\r\n", name, kHostname, addr[0], addr[1], addr[2],
               addr[3]);
    }
}

// Pings addr, trying a second time if the first one fails. The first packet to
// a newly-up network can time out while the gateway's hardware address is
// still being looked up (ARP).
static long pingWithRetry(const IPAddress &addr)
{
    long t = Ethernet.ping(addr);
    if (t < 0)
    {
        t = Ethernet.ping(addr);
    }
    return t;
}

// Program setup.
void setup()
{
    Serial.begin(115200);
    while (!Serial && (millis() < 4000))
    {
        // Wait for Serial
    }
    printf("\n\rStarting...\r\n");

    Ethernet.onLinkState([](bool state) { printf("[Ethernet] Link %s\r\n", state ? "ON" : "OFF"); });

    // Set up a callback for when the Ethernet address changes.
    //
    // These callbacks run from inside the network stack, in the middle of
    // processing the DHCP reply, so they must not block. Calls like
    // hostByName() or ping() wait on the stack and run it again from within
    // itself. Just note the change here and do the lookup in loop().
    Ethernet.onAddressChanged([]() {
        if (Ethernet.localIP() != INADDR_NONE)
        {
            printAddresses("Ethernet", Ethernet.interfaceName(), Ethernet.localIP(), Ethernet.gatewayIP());
        }
        pingAddrEth = INADDR_NONE; // Resolve again in loop()
    });

    WiFi.onLinkState([](bool state) { printf("[WiFi] Link %s\r\n", state ? "ON" : "OFF"); });
    // Set up a callback for when the WiFi address changes.
    WiFi.onAddressChanged([]() {
        if (WiFi.localIP() != INADDR_NONE)
        {
            printAddresses("WiFi", WiFi.interfaceName(), WiFi.localIP(), WiFi.gatewayIP());
        }
        pingAddrWiFi = INADDR_NONE; // Resolve again in loop()
    });

    printf("Starting Ethernet with DHCP...\r\n");
    if (!Ethernet.begin())
    {
        printf("Failed to start Ethernet\r\n");
    }
    printf("Starting WiFi with DHCP, joining \"%s\"...\r\n", WIFI_SSID);
    if (!WiFi.begin(WIFI_SSID, WIFI_PASSPHRASE))
    {
        printf("Failed to start WiFi\r\n");
    }

    // Ethernet.loop() (called from yield()) moves both interfaces along
    if (!Ethernet.waitForLocalIP(kDHCPTimeout))
    {
        printf("No Ethernet address yet\r\n");
    }

    // Wait for WiFi to obtain a local IP address.
    if (!WiFi.waitForLocalIP(kDHCPTimeout))
    {
        printf("No WiFi address yet (status=%u)\r\n", WiFi.status());
    }
    else
    {
        uint8_t bssid[6];
        if (WiFi.BSSID(bssid) != nullptr)
        {
            printf("[WiFi] SSID=%s BSSID=%02X:%02X:%02X:%02X:%02X:%02X RSSI=%ld dBm\r\n", WiFi.SSID(), bssid[0],
                   bssid[1], bssid[2], bssid[3], bssid[4], bssid[5], static_cast<long>(WiFi.RSSI()));
        }
    }
}

// Main program loop.
void loop()
{
    static unsigned long pingTimer = millis();
    if ((millis() - pingTimer) >= kPingInterval)
    {
        // Note: a ping is routed out the interface whose subnet holds the
        // address, otherwise out the default interface (Ethernet, unless
        // changed with setAsDefaultInterface()). An internet host like
        // kHostname is on neither subnet, so both pings take the default route.

        // ETHERNET
        resolveHost("Ethernet", Ethernet.localIP(), pingAddrEth);
        if (pingAddrEth != INADDR_NONE)
            printPing("Ethernet", kHostname, pingAddrEth, pingWithRetry(pingAddrEth));

        // WIFI
        resolveHost("WiFi", WiFi.localIP(), pingAddrWiFi);
        if (pingAddrWiFi != INADDR_NONE)
            printPing("WiFi", kHostname, pingAddrWiFi, pingWithRetry(pingAddrWiFi));

        pingTimer = millis();
    }
}

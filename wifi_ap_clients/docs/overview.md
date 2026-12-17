# Glyph-C3 access-point client monitor

## Operation

ESP32-C3 runs an isolated WPA2-Personal access point named **Connect for free RAM**.
The configured demonstration password is in `firmware/configs/app_config.h`; replace
it before use outside a bench demonstration. No password is printed by the app.
Channel 1, four clients, and a ten-second client-summary interval are configured
there. The default ESP-IDF AP interface provides 192.168.4.1/24 and DHCP.
There is no internet forwarding, DNS service, captive portal, or browser page.
A phone may warn that this network has no internet; choose to remain connected.

The existing serial-console configuration is preserved. UART0 board signals are
TX21/RX20. USB D-/D+ are GPIO18/19. No GPIO, LED, or button is configured here.

## Serial information

Association and disassociation events show MAC, association ID, and disconnect
reason when available. Every ten seconds the firmware queries current Wi-Fi
associations and prints count and MACs, then looks up DHCP lease addresses.
An unavailable address is reported as unknown/pending. A DHCP lease is historical
server knowledge, not proof of the client's actual current address. Static-IP
clients, randomized MACs, hostnames, device model, OS, and browsing activity cannot
be reliably identified by this implementation.

Event callbacks copy data into a fixed 16-entry queue without waiting. A single
worker consumes it. Overflow counts are protected with an RTOS critical section
and reported at the next periodic snapshot; missed transition history is not
invented. Snapshots query live associations rather than maintaining an event cache.
Snapshots may race with a connect/disconnect and reflect a momentary view.
Missed periods coalesce. No retry loop or automatic NVS erase is performed.
Startup failure logs the failing operation and requires reset before another try.

## Modules and resources

- `firmware/app/app.c`: startup orchestration.
- `firmware/interfaces/ap_monitor.h`: vendor-neutral startup contract.
- `firmware/platforms/esp32/ap_monitor.c`: owns IDF Wi-Fi, event queue, task,
  and serial monitoring. Network resources remain allocated until reset.
- `firmware/configs/app_config.h`: credentials, capacity, channel, and worker limits.

A separate service/client table is deliberately unnecessary: no product decision
logic or cached state is needed beyond SDK snapshots. The SDK allocates network
resources and one monitoring task at startup; task allocation is checked, its
4096-byte stack is fixed, and its lifetime is until reset. There are no application
malloc/free calls or per-event allocations. NVS initialization failures do not erase data.

## Build and deploy

Use FirmGen's **Build only** or **Build, flash & monitor** action for this project.
After flashing, look for `AP ready`, connect a client, then look for its connected
MAC event and a subsequent `Connected clients` summary with a DHCP lease.
Disconnect it and check that a later snapshot removes it.

## Validation status

Target build succeeded with ESP-IDF v5.5 and was flashed to the ESP32-C3 on
COM11. A second deploy corrected the image header to the detected 4 MB flash.
The fresh serial capture showed DHCP started at 192.168.4.1, the configured SSID
reported ready, and periodic connected-client counts of zero. No runtime fault
was detected in the 23-second capture. Evidence: observation:700e3f07-23e5-4959-b622-3775d2403587.
No connected-client transaction was observed; this establishes startup only.
No host behavior tests have run. Pending checks: valid/wrong password,
DHCP assignment, zero/four clients, rejected fifth client, reconnects, static IP,
randomized MAC, event overflow, reset, NVS failure, task-allocation failure, and
extended heap/stack stability. Serial messages alone do not prove authentication
or client-side network behavior.

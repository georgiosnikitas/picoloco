---
title: 'Story 1.3: Bring the Pico online over trusted Wi-Fi'
type: 'feature'
created: '2026-11-30'
status: 'done'
baseline_revision: '700a02c334ed7f5fa658f05072d0119d8c33d8a1'
review_loop_iteration: 0
followup_review_recommended: true
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
warnings: [oversized]
deferred:
  - summary: >-
      Wi-Fi join, rejoin, mDNS and SNTP behavior on a real Pico 2 W has not been exercised.
    evidence: |-
      WifiLink and main.cpp only compile and link. WifiLinkEventsTest drives synthetic interface events whose order comes from reading the Mongoose and cyw43 sources. Settled by flashing with real credentials, checking the online and time-synced lines and picoloco.local, then power-cycling the access point (the spec's manual acceptance criterion).
    location: >-
      src/adapters/platform/wifi_link.cpp
    severity: medium (unverified)
---

<intent-contract>

## Intent

**Problem:** The firmware never starts networking. Mongoose's Pico W driver auto-init is disabled until real credentials can be supplied, so the Pico cannot join Wi-Fi. It also has no wall-clock time for certificate validation, cannot open verified TLS to Spotify, and cannot be found on the LAN.

**Approach:** Bring Wi-Fi up from `ports::ConfigStore` credentials, with rejoins driven by driver events. Sync time over Mongoose SNTP and advertise `picoloco.local`. Add an upstream TLS transport that, after the first time sync, opens verified, reusable, deadline-bounded connections to the two Spotify hosts. Timing and connection policy live in host-tested core state machines; the adapters stay thin.

## Boundaries & Constraints

**Always:**
- Existing conventions still apply:
  - C++20 with `-fno-exceptions -fno-rtti` and fixed-capacity types.
  - No `new`, `malloc`, `std::string`, `std::vector` or `std::function`; the heap is used only inside Mongoose.
  - One primary type per file.
  - `src/core` uses only the standard library and stays host-testable.
- Core decisions take monotonic `now_ms` arguments. Adapters read time through a new `ports::Clock` port, backed by Mongoose's `mg_millis()`.
- `core::Backoff` is the only retry policy (AD-11):
  - The n-th consecutive failure waits a jittered delay in `[max(1 s, d/2), d]`, where `d = min(60 s, 1 s·2^(n−1))`.
  - The jitter comes from a caller-supplied random `uint32_t` (`mg_random`).
  - A success resets the policy.
- Wi-Fi starts only when the SSID and password are non-empty.
  - Replicate `MG_TCPIP_DRIVER_INIT`, but with ConfigStore credentials copied into NUL-terminated buffers that live as long as the interface.
  - Use DHCP (`ip = 0`), `enable_req_dns`, and `dhcp_name = "picoloco"`.
  - The driver init starts the first asynchronous join.
  - A rejoin calls `mg_wifi_connect` only from `MG_TCPIP_EV_*` events or the stack's 1 s tick. Rejoin after link loss, after `MG_TCPIP_EV_WIFI_CONNECT_ERR`, or when a join has produced no link for 30 s, each time after a backoff delay. Reset the backoff when the link comes up.
- In firmware `main`, call `mg_log_set(MG_LL_INFO)` before any other Mongoose call. The default level is `MG_LL_DEBUG`, at which `mg_wifi_connect` prints the SSID.
- SNTP:
  - Use `mg_sntp_connect` against `udp://pool.ntp.org:123`, with at most one attempt in flight, and only while the interface is `MG_TCPIP_STATE_READY`.
  - The first attempt runs as soon as the interface is ready after boot. After each success, the next attempt runs 6 h later.
  - A failure retries with backoff. Failures include Mongoose's 3 s timeout and a close without `MG_EV_SNTP_TIME`.
  - The first success latches "time trusted" for the rest of the boot.
- TLS transport for `https://api.spotify.com:443` and `https://accounts.spotify.com:443`:
  - On `MG_EV_CONNECT`, call `mg_tls_init` with `ca` set to the embedded `certs/roots.pem` and `name` set to the host.
  - Refuse requests until time is trusted.
  - Keep at most one connection per host. Reuse it for sequential requests, and reopen it lazily after any close.
  - Allow one outstanding request per host.
  - Each request has a 10 s deadline, measured from acceptance to a complete response and covering DNS, connect and handshake. When the deadline expires, report a timeout failure and close the connection.
  - Every accepted request ends in exactly one response or failure callback.
  - Set `MG_ENABLE_CHACHA20 0` so handshakes use AES-128-GCM.
- `certs/roots.pem` contains exactly DigiCert Global Root G2 and Starfield Root Certificate Authority - G2. The build embeds only their certificate blocks, into a header in the build directory. In the firmware, only the transport can include that header.
- mDNS uses `mg_mdns_listen(&mgr, fn, "picoloco")`, called only after `mg_tcpip_init` has set `mgr.ifp`. It answers A queries for `picoloco.local` with the current IP.
- USB stdio lines:
  - `picoloco: online ip=<a.b.c.d> host=picoloco.local` each time the interface becomes READY.
  - `picoloco: wifi link lost`.
  - `picoloco: wifi join failed reason=<no_network|bad_auth|failed>`.
  - `picoloco: wifi driver init failed`.
  - `picoloco: time synced`.
  - `picoloco: time sync failed`.
  - The 5 s status line appends ` ip=<a.b.c.d>` while the interface is READY.

**Never:**
- Issue upstream Spotify requests from firmware; stories 1.5 and 1.6 wire the transport in.
- Add HTTP routes or the console, token handling, the flash store, the watchdog, `ports::Log`, `/api/diag`, Retry-After handling or new status transitions such as `offline`. Status stays `starting` or `unprovisioned`.
- Set `skip_verification`, or start TLS without the bundle and host name.
- Block inside handlers: no `sleep_ms`, busy-waits or blocking cyw43 connect calls.
- Print credentials, the config generation or upstream bodies.
- Modify vendored Mongoose, or link lwIP, mbedTLS or new SDK libraries.
- Set the Wi-Fi country code or power management.
- Use DHCP-provided SNTP servers.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Boot online | SSID and password set; AP in range | Asynchronous join, then a DHCP lease. Prints the `online` line, and `picoloco.local` resolves to the IP. Status lines keep their 5 s cadence. | — |
| No Wi-Fi credentials | SSID or password empty, including no config | No driver init, mDNS or SNTP. The status line shows `unprovisioned` with no `ip=`. | Build succeeds |
| Join fails | Wrong password, AP absent, or no link 30 s after a join | Prints `join failed` with the reason (none on timeout). Rejoins after a backoff delay (1 s up to 60 s). | Never blocks; retries forever |
| Link lost | AP disappears after READY | Prints `wifi link lost`, and `ip=` disappears from the status line. After a backoff rejoin, the `online` line repeats with the possibly new IP. | Time trust is kept |
| Not yet synced | Interface READY, no SNTP success yet | Status stays `starting`. The transport refuses requests without opening a connection. | A failed attempt prints `time sync failed` and retries with backoff |
| Synced | SNTP reply received | Prints `time synced` and latches trust. The next sync runs 6 h after each success. | A failed resync retries with backoff; trust is kept |
| Idle host | Time trusted; no connection | Opens one TLS connection (CA = the bundle, name = the host) and sends. Later requests reuse it; any close leads to a lazy reopen. | — |
| Busy host | A request is outstanding or the connection is closing | The request is refused synchronously. No second connection opens. | The caller retries later |
| No response | 10 s after acceptance | Exactly one timeout callback; the connection closes. | — |
| Untrusted peer | Host name not in the certificate's SAN, or the chain is not anchored in the bundle | The handshake is rejected and the request fails as connection lost. | Never falls back to an unverified connection |
| Unsolicited response | A response arrives with no request outstanding (e.g. an idle 408) | The connection closes; the next request reopens it. | — |

</intent-contract>

## Code Map

- `src/app/main.cpp:32-43` -- Composition root: the 5 s status timer and the `mg_mgr_poll(&mgr, 10)` loop.
- `src/adapters/mongoose_config.h:6-20` -- The single Mongoose configuration point (AD-1). The `MG_ENABLE_TCPIP_DRIVER_INIT 0` comment defers driver init to this story. Mongoose defaults `MG_ENABLE_CHACHA20` to 1 (`mongoose.h:1364-1366`), which offers only the ChaCha20 cipher.
- `src/core/provisioned_config.hpp:30-33` -- `is_complete()`. `boot_status` (`src/core/boot_status.cpp:5-7`) remains the status source and does not change.
- `src/ports/config_store.hpp:9-17` -- Port shape to mirror for `ports::Clock`.
- `tests/core/boot_status_test.cpp:10-24` and `tests/fakes/fake_config_store.hpp` -- Core test patterns.
- `CMakeLists.txt` -- Relevant anchors:
  - `:54` core library sources.
  - `:66` always-run config generator.
  - From `:77`: firmware sources, generated-include scoping (`:88`), the allowed link set, and the post-build lwIP/mbedTLS check (`:102`).
- `tests/CMakeLists.txt` -- Relevant anchors:
  - `:14-21` `host_tests`.
  - `:23-50` adapter executables built with a generator and a per-target include.
  - `:52-82` Python ctests that use `PICOLOCO_TEST_WORK_DIR`.
- `CMakePresets.json:47-58` -- The single `host` test preset (`noTestsAction: error`).
- `tools/gen_config.py:139-162` -- `write_private` and `write_if_changed`, an atomic writer to reuse. `tests/tools/test_gen_config.py:19-24` shows the import pattern.
- `README.md:28-54` -- Firmware, status-line and configuration docs.
- Vendored Mongoose 7.24 (read-only):
  - `mongoose.h:5556-5574` -- Pico W init macro. It sets `driver`, `driver_data`, `recv_queue.size = 8192` and `mac[0] = 2`.
  - `mongoose.h:4613-4646` -- `mg_wifi_data` and `mg_wifi_connect`.
  - `mongoose.h:4752-4800` -- `mg_tcpip_if`. It has no user-data pointer for the `fn` callback.
  - `mongoose.h:4738-4812` -- Event and state constants.
  - `mongoose.c:11951-11984` -- If driver init fails, `mgr->ifp` stays NULL.
  - `mongoose.c:34166-34307` -- Pico W driver:
    - Driver init starts an asynchronous join.
    - Nothing rejoins after link loss.
    - `WIFI_CONNECT_ERR` fires when cyw43 reports a negative status during a join.
    - `mg_wifi_connect` logs the SSID at DEBUG.
  - `mongoose.c:11752-11768,11862` -- Link loss clears the IP and sets the state to DOWN, and DHCP reruns. The 1 s tick fires at `:11862`.
  - `mongoose.c:7940` -- The default log level is DEBUG.
  - `mongoose.c:2793-2803,12193-12197` -- `mg_mdns_listen` calls `mg_multicast_add`, which dereferences `mgr->ifp`.
  - `mongoose.c:2475-2483,2352-2360` -- A queries that match `fn_data` are answered automatically with `ifp->ip`.
  - `mongoose.c:16020-16099` -- `mg_now()` and `mg_boot_timestamp_ms`. `sntp_cb` expires an attempt after 3 s and closes after each reply.
  - `mongoose.c:21279` -- If the clock is unset, TLS with a CA starts its own SNTP to time.google.com.
  - `mongoose.c:19970` -- Certificate dates are checked against `mg_now()`.
  - `mongoose.h:2807-2843` -- `mg_tls_opts` and `mg_tls_init`.
  - `mongoose.c:12102-12105` -- Writes wait until connect and handshake finish.
- `~/.pico-sdk/sdk/2.3.1/lib/cyw43-driver/src/cyw43_ctrl.c:353-437,613-630` -- Link-down events never trigger a rejoin. `CYW43_LINK_FAIL`, `CYW43_LINK_NONET` and `CYW43_LINK_BADAUTH` are -1, -2 and -3.
- Root sources: https://cacerts.digicert.com/DigiCertGlobalRootG2.crt.pem and https://certs.starfieldtech.com/repository/sfroot-g2.crt. Both match `/etc/ssl/cert.pem` and curl's Mozilla bundle. SHA-256 fingerprints of the DER encoding:
  - DigiCert Global Root G2 (expires 2038-01-15): `CB3CCBB76031E5E0138F8DD39A23F9DE47FFC35E43C1144CEA27D46A5AB1CB5F`.
  - Starfield Root Certificate Authority - G2 (expires 2037-12-31): `2CE1CB0BF9D2F9E102993FBE215152C3B2DD0CABDE1C68E5319B839154DBB7F5`.

## Tasks & Acceptance

**Execution:**
- `src/adapters/mongoose_config.h` -- Add `MG_ENABLE_CHACHA20 0` and point the driver-init comment at `WifiLink`. This keeps the single configuration point accurate.
- `src/ports/clock.hpp`, `src/adapters/platform/mongoose_clock.hpp` -- Add `ports::Clock` (`now_ms()`) and its `mg_millis()` adapter. This gives adapters the conventional time source.
- `src/core/backoff.{hpp,cpp}` -- Implement the AD-11 policy above, with a saturating failure count. SNTP and Wi-Fi share it now, and story 1.12 reuses it.
- `src/core/time_sync.{hpp,cpp}` -- Implement the SNTP schedule: whether an attempt is due (which also marks it in flight), success, failure, and the trusted latch. This gives the 6 h cadence and the TLS gate.
- `src/core/wifi_supervisor.{hpp,cpp}` -- Track join started, link up, disconnected (link lost or join failed), and a 1 s tick that applies the 30 s join timeout and reports when a rejoin is due. This makes rejoins event-driven.
- `src/core/upstream_channel.{hpp,cpp}` -- Hold per-host connection, request and deadline state:
  - begin a request → not trusted, busy, open, or reuse;
  - complete → false when no request is outstanding;
  - expire → true at most once;
  - abandon the connection;
  - connection closed → true when an outstanding request failed with it.
  
  This puts the AD-7 policy in core, where it can be tested on the host.
- `src/core/provisioned_config.hpp` -- Add `has_wifi_credentials()`, which is true when the SSID and password are both non-empty. It gates Wi-Fi bring-up.
- `certs/roots.pem` -- Add the two roots. Precede each with `#` comment lines giving its subject, SHA-256 fingerprint, expiry and source. This is the AD-7 trust bundle.
- `tools/gen_roots.py` -- Take `--pem` and `--output`, and emit only the CERTIFICATE blocks as a `constexpr char` literal.
  - Reject a file that has no certificate, contains any other PEM block type (such as a key), or has base64 that does not decode.
  - Write only on change through `gen_config.write_if_changed`.
  - On error, print to stderr, exit 1 and leave no partial output.
- `src/adapters/platform/wifi_link.{hpp,cpp}` -- Firmware only. Handles Wi-Fi bring-up and rejoins, READY and IP tracking and printing, and mDNS.
  - The callback has no user data, so keep one instance.
  - If `mgr.ifp` is NULL after init, print the driver-init error and skip mDNS.
  - If `mg_wifi_connect` returns false, count it as a failed join (`reason=failed`).
- `src/adapters/platform/sntp_clock.{hpp,cpp}` -- `poll(network_ready)` drives `TimeSync` through `mg_sntp_connect` and prints the sync lines. If `mg_sntp_connect` returns NULL, count it as a failed attempt. Must compile for the host.
- `src/adapters/spotify/upstream_transport.{hpp,cpp}` -- The transport described above. Must compile for the host.
  - `send(host, method, target, headers, body, listener)` writes an HTTP/1.1 request with `Host` and `Content-Length` headers.
  - Refusals are synchronous and never call the listener. Refusals include a connection that cannot be created.
  - The listener receives the `mg_http_message`, or a timeout or connection-lost failure.
  - Expose a `connections_opened(host)` count.
  - A constructor overload takes endpoint overrides `{url, tls_name, ca_pem}` for tests. No field can disable verification.
- `src/app/main.cpp` -- Set the log level, start `WifiLink` only when `has_wifi_credentials()`, add a 1 s timer that calls `SntpClock::poll(wifi.ready())`, and add `ip=` to the status line. Do not construct the transport.
- `CMakeLists.txt` -- Add the new core sources to both builds and the new adapter sources to the firmware. Generate the roots header in both presets with an `add_custom_command` that depends on the script and `certs/roots.pem`, writing to `build/<preset>/generated_certs/`. In the firmware, scope that include directory to the transport's translation unit only.
- `tests/core/{backoff,time_sync,wifi_supervisor,upstream_channel}_test.cpp`, `tests/core/boot_status_test.cpp`, `tests/CMakeLists.txt` -- Cover every matrix row that core can observe:
  - the exact 10 s and 6 h boundaries;
  - exactly one failure report per request;
  - the 30 s join timeout;
  - the backoff cap, with no overflow at large n;
  - a Wi-Fi-only config: status `unprovisioned`, yet `has_wifi_credentials()` is true.
- `tests/tools/test_tls_trust.py`, `tests/CMakeLists.txt` -- Add the `tls_trust` ctest:
  - the committed bundle contains exactly the two fingerprints;
  - the generator round-trips the bytes;
  - the generator rejects keys, empty files and garbage without writing output;
  - no file under `src/` sets `skip_verification` to anything other than `false`.
- `tests/adapters/spotify_tls_live_test.cpp`, `tests/CMakeLists.txt`, `CMakePresets.json` -- Add a host test executable labelled `network`.
  - Build it from the transport, `SntpClock`, `MongooseClock`, the generated roots header and `mongoose.c`. Mirror the TLS-relevant settings from `mongoose_config.h` as compile definitions: `MG_TLS=MG_TLS_BUILTIN`, `MG_ENABLE_CHACHA20=0`, `MG_IO_SIZE=2048`, `MG_MAX_RECV_SIZE=20480`.
  - The `host` test preset excludes the `network` label; a new `host-network` preset includes only it.
  - Cases:
    - a request is refused before the first sync;
    - each host answers two requests, with `connections_opened == 1`;
    - a `tls_name` of `example.com` fails as connection lost;
    - `accounts.spotify.com` with only the DigiCert part of the bundle fails as connection lost. The test may slice that part from the generated header, which its target may include.
- `README.md` -- Document:
  - Wi-Fi, the DHCP hostname, mDNS and the IP fallback;
  - the USB lines;
  - SNTP and how it gates TLS;
  - `certs/roots.pem`: its contents, fingerprints and update steps;
  - `ctest --preset host-network`;
  - that credentials are never printed.

**Acceptance Criteria:**
- Given a checkout without `config.local`, when the `host` preset is configured and built and `ctest --preset host` runs offline, then all tests pass, and core translation units still see only `src/` include paths.
- Given internet access, when `ctest --preset host-network` runs, then the transport completes verified exchanges with both Spotify hosts over AES-128-GCM using only the embedded roots. It reuses one connection per host, refuses requests before the first SNTP sync, and fails a wrong host name and a bundle that lacks the issuing root.
- Given the `pico2_w` preset without `config.local`, when it is built, then the UF2 links the new adapters and the lwIP/mbedTLS map check passes. The firmware boots `unprovisioned` without starting Wi-Fi.
- Given a Pico flashed with valid Wi-Fi credentials (manual check), when it boots and the AP is later power-cycled, then:
  - USB shows the `online` and `time synced` lines, and the status line includes `ip=`;
  - `picoloco.local` resolves on the LAN;
  - status lines keep a 5 s cadence throughout;
  - after the AP returns, the Pico rejoins and prints its IP again;
  - no output contains a credential.

## Spec Change Log

## Review Triage Log

### 2026-11-30 — Review pass
- verdicts: 46 findings — high 0, medium 10, low 22, false 13, maybe-false 1
- note: the first verification-gap run stalled (~70 min, no tool calls, no answer to a status message) and was relaunched at the user's request; its rows below come from the relaunch.
- findings:
  - `[medium]` `[patch]` blind: the live "bundle without the issuing root" case used one certificate, so Mongoose took its single-CA path, not the bundle path the firmware uses.
    - Fix: the live test now uses a two-certificate bundle without Starfield (DigiCert twice).
    - Check: run live, it fails with "failed to find issuing CA in bundle".
  - `[low]` `[patch]` blind: the `start_tls` guard for a missing host name or CA is untested.
    - Fix: added offline `UpstreamTransportTest.TlsNeverStartsWithoutAHostNameOrTrustAnchors`.
    - Check: without the guard the handshake stalls and the test fails; mutation-checked.
  - `[medium]` `[patch]` blind: the transport's logic is tested only by the opt-in live suite (deadline, kNoConnection, truncated, `Connection: close`, unsolicited).
    - Fix: new offline `upstream_transport_test` covers the time gate, kNoConnection and the deadline wiring.
    - The TLS-server-only branches are the VG4 row.
  - `[medium]` `[patch]` blind: `sntp_clock_test` misses a NULL connect and a silent server.
    - Fix: added `AConnectionThatCannotBeCreatedIsAFailedAttempt`, mutation-checked.
    - A silent server ends in the same close-without-time path that the kiss-of-death test already pins.
  - `[medium]` `[patch]` blind: any parseable SNTP reply latches trust, because Mongoose applies the time before reporting it.
    - Fix: `SntpClock` now counts replies dated before 2026-11-30 as failed attempts and restores `mg_boot_timestamp_ms`.
    - Check: fake-server test with a 1990 reply, mutation-checked.
  - `[low]` `[patch]` blind: every failure is reported as kConnectionLost, and a "net down" send (mongoose.c:12172-12176) is followed by a misleading second "OOM" error.
    - Fix: "OOM" is now raised only when Mongoose has not already closed the connection.
    - The two failure kinds stay as the spec defines them, and Mongoose already logs the specific reason.
  - `[low]` `[reject]` blind: `send()` can reuse a connection that Mongoose has flagged as closing but not yet closed.
    - The window is one poll iteration and costs one kConnectionLost, which the caller's backoff retries.
    - The fix would add a guard.
  - `[low]` `[reject]` blind: `write_request` does not validate CRLF, header injection or duplicate headers, and `Host` drops non-default ports.
    - Callers are internal request builders bound by the documented CRLF contract, and a malformed request fails visibly at the server.
    - Validation would add branches and a new result.
  - `[low]` `[reject]` blind: the `skip_verification` regex misses `|=`, positional initialization and `memset`.
    - It catches the conventional forms, and the live negative tests pin the transport's verification.
    - Broader static analysis would add complexity.
  - `[low]` `[reject]` blind: `gen_roots.py` embeds any decodable base64 as a certificate.
    - `tls_trust` pins the committed bundle to the two exact fingerprints in the default suite, and Mongoose rejects a broken root at handshake.
    - X.509 parsing would add complexity.
  - `[low]` `[reject]` blind: the host tests' copies of the Mongoose settings can drift from `mongoose_config.h`.
    - Only the I/O sizes could drift; the cipher setting is `static_assert`ed in the transport.
    - Deriving the settings would add build machinery.
  - `[low]` `[patch]` blind: the README overstated how little Mongoose prints. Its hex dump of an unparseable reply ignores the log level (mongoose.c:5317, 7987), and it prints "Network is down" every second while offline.
    - Fix: the README now states both.
  - `[false]` `[reject]` blind: "mDNS breaks permanently and silently" is disproved.
    - The listener closes only through `mg_send`'s "net down" error, and `on_mdns` sends nothing unless the interface is READY.
    - `mg_mdns_listen` fails only if allocation fails right after boot.
    - The suggested AP power-cycle mDNS step would need a spec edit.
  - `[low]` `[patch]` blind: lifetimes relative to Mongoose are undocumented.
    - Fix: `SntpClock`, `UpstreamTransport`, its `Listener` and `WifiLink` now state they must outlive their connections, or the program.
  - `[low]` `[reject]` blind: the ` ip=` suffix on the status line is untested.
    - It is cosmetic output in the composition root; `WifiLinkEventsTest` tests the `ready()` and `ip_text()` it prints.
    - Extracting a formatter would add surface.
  - `[low]` `[patch]` blind: the README omits that the live test assumes DigiCert is the first root, that text outside comments and blocks is rejected, and that the live tests need UDP/123 and DNS.
    - Fix: all three added to the README.
  - `[low]` `[reject]` blind: the Wi-Fi backoff resets on association, before DHCP, so a flapping AP causes rejoins about every second.
    - That reset point is the spec's rule, and the only harm is log noise from a misbehaving AP.
    - A stable-period rule would add state.
  - `[low]` `[reject]` blind: `random_u32()` is duplicated and the jitter source can't be injected.
    - These are two five-line copies of one `mg_random` call; injection would add a port just for test precision.
  - `[medium]` `[patch]` edge: an implausible SNTP time latches trust — same root cause and fix as the blind SNTP row above.
  - `[false]` `[reject]` edge: "an SSID or password containing NUL" is disproved: `gen_config.value_problem` rejects NUL (tools/gen_config.py:79-80), so the compiled config cannot contain one.
  - `[false]` `[reject]` edge: "`mg_tcpip_init` OOM leaves NULL frame buffers" is disproved.
    - The ~10 KB of buffers are allocated at boot from an otherwise untouched heap on a 520 KB device.
    - Mongoose's own init macro does the same.
  - `[false]` `[reject]` edge: "an ignored NULL from `mg_mdns_listen`" is disproved: it returns NULL only if allocation fails right after boot (mongoose.c:2793-2803).
  - `[low]` `[reject]` edge: reuse while the connection is draining or closing — same as the blind reuse row.
  - `[low]` `[reject]` edge: header CRLF and injection validation — same as the blind `write_request` row.
  - `[false]` `[reject]` edge: "HEAD or 304 replies stall until the deadline" is disproved.
    - No caller sends HEAD or conditional requests.
    - Mongoose already treats 204 as bodiless (mongoose.c:4503-4504), and a stall would still end loudly as a timeout.
  - `[low]` `[reject]` edge: non-X.509 DER in a CERTIFICATE block — same as the blind `gen_roots.py` row.
  - `[low]` `[patch]` edge: the SNTP test fixture dereferences a NULL listener before the `listening()` assertion runs.
    - Fix: `url()` now returns an empty string for a NULL listener.
  - `[low]` `[patch]` edge: the live test's DigiCert slice depends on block order.
    - A reorder fails loudly; the README and the test comment now say DigiCert must stay first.
  - `[low]` `[reject]` edge: `skip_verification` regex bypass — same as the blind regex row.
  - `[false]` `[reject]` edge: "a failed first join leaves Wi-Fi off" is disproved.
    - `cyw43_wifi_join` fails synchronously only for keys over 64 bytes or an unsupported auth type (cyw43_ll.c:2051-2076). Neither is possible with the 64-byte cap and fixed WPA2.
    - So a NULL `mgr.ifp` means the chip itself failed, as the driver-init line says.
  - `[false]` `[reject]` intent: "firmware cannot open Spotify TLS, so AC3 exists only in host-run code" is disproved.
    - AC3 is conditional ("Given a Spotify TLS connection is opened"), and the epic makes stories 1.5 and 1.6 the first callers.
    - The firmware compiles the transport, and it is verified live on the host.
  - `[false]` `[reject]` intent: "status does not follow the time sync" is disproved: the AC requires `starting` until the first sync, which holds; other statuses belong to stories 1.6 and 1.12.
  - `[false]` `[reject]` intent: "the negotiated cipher is never checked" is disproved: with `MG_ENABLE_CHACHA20 0` Mongoose offers only TLS_AES_128_GCM_SHA256 (mongoose.c:19187-19190), so every completed handshake used it.
  - `[false]` `[reject]` intent: "a Wi-Fi-only config goes online while `unprovisioned`" is disproved: that is the AC's Given ("valid Wi-Fi credentials"), and the status stays `unprovisioned`.
  - `[false]` `[reject]` intent: "mDNS answers A queries but sends no announcements" is disproved: the architecture fixes the responder as `mg_mdns_listen(&mgr, fn, "picoloco")`, and A answers are what resolve `picoloco.local`.
  - `[low]` `[patch]` intent: tracking files not updated.
    - Fix: `sprint-status.yaml` marks 1-3 done at finalization, and the spec is committed with the change.
  - `[false]` `[reject]` intent: "NFR1 not measured" is disproved.
    - `arm-none-eabi-size` reports text 409,816 B and bss 15,512 B, far inside 4 MB and 520 KB.
    - Peak runtime measurement is story 1.15's AC.
  - `[maybe-false]` `[defer]` intent: Wi-Fi, mDNS and time behavior on real hardware is unexercised; the tests use synthetic events derived from the Mongoose source.
    - If wrong, this would be medium.
    - Settled by flashing with real credentials and power-cycling the AP (the manual AC).
  - `[medium]` `[patch]` intent: the transport's timeout, close, unsolicited and truncated paths, and the status suffix, are untested.
    - Same root cause as the blind "transport only tested live" row; the status suffix is the rejected blind status-line row.
  - `[medium]` `[patch]` verification-gap: the pre-sync refusal is only tested in the opt-in network suite.
    - Fix: `UpstreamTransportTest.RefusesEveryHostUntilTimeIsTrusted` now runs offline in `ctest --preset host`.
  - `[medium]` `[patch]` verification-gap: the kNoConnection cleanup is untested.
    - Fix: `AConnectionThatCannotBeCreatedIsRefusedAndLeavesTheHostUsable` uses an empty URL; the second send returns kNoConnection, not kBusy. Mutation-checked.
  - `[medium]` `[patch]` verification-gap: the 10 s deadline wiring is untested.
    - Fix: `ARequestWithoutAResponseTimesOutOnceAfterTenSeconds` uses a silent loopback listener and a FakeClock.
    - It checks: nothing at 9,999 ms, one kTimeout at 10,000 ms, no second callback, and a new connection on the next request. Mutation-checked.
  - `[low]` `[reject]` verification-gap: the adapter branches for truncated, unsolicited and `Connection: close` responses are untested.
    - They are thin wrappers over `UpstreamChannel` decisions that core tests pin (`UnsolicitedResponseClosesTheConnection`, `AbandonedConnectionIsNotReused`).
    - Exercising them needs a loopback TLS server with committed test key material, and no caller exists before stories 1.5 and 1.6.
  - `[medium]` `[patch]` verification-gap: a NULL `mg_sntp_connect` is untested — same as the blind SNTP-test row; same new test.
  - `[low]` `[reject]` verification-gap: the log level and the Wi-Fi gate in `main.cpp` are only checked by hand.
    - They are two commented lines in the composition root, and the manual hardware AC covers both. A firmware boot harness would be out of proportion.
    - The reviewer filed it as defer, but this story caused it and it is not maybe-false.
  - `[false]` `[reject]` verification-gap (other): "a first join that fails synchronously leaves Wi-Fi off" is disproved, for the same reason as the edge failed-first-join row.

## Design Notes

Planning experiments on 2026-11-30 used vendored Mongoose 7.24, built for the host with the built-in TLS stack, only the two roots, and `MG_ENABLE_CHACHA20=0`:
- Both hosts completed verified TLS 1.3 handshakes with AES-128-GCM, and sequential requests reused one connection.
- With `example.com` as the TLS name, the handshake failed with "failed to verify host".
- Each host failed with "failed to verify CA" when the bundle held only the other root.
- With the clock moved 15 years ahead, the certificate was rejected as no longer valid.

The live chains are:
- `api.spotify.com`: leaf `*.spotify.com` ← DigiCert Global G2 TLS RSA SHA256 2020 CA1 ← DigiCert Global Root G2.
- `accounts.spotify.com`: leaf ← Certainly Intermediate R1 ← Starfield Root G2.

The `*.spotify.com` wildcard also matches `accounts.spotify.com`, so negative host-name tests must use a non-Spotify name. If the CA or the name is omitted, Mongoose silently skips the chain or host-name check, which positive tests cannot detect. That is why the transport accepts endpoint overrides: they make negative live tests possible.

```cpp
case MG_EV_CONNECT: {  // per-host slot owns `endpoint`
  mg_tls_opts opts{};  // skip_verification stays false
  opts.ca = mg_str_n(endpoint.ca_pem.data(), endpoint.ca_pem.size());
  opts.name = mg_str_n(endpoint.tls_name.data(), endpoint.tls_name.size());
  mg_tls_init(c, &opts);
  break;
}
```

In this story the firmware opens no upstream connection. The transport's gate keeps future callers from starting TLS before the first sync. `MG_ENABLE_CHACHA20 0` matches the AES-128-GCM handshake that the architecture's prototype check expects.

## Verification

**Commands:**
- `~/.pico-sdk/cmake/v4.3.4/bin/cmake --preset host && ~/.pico-sdk/cmake/v4.3.4/bin/cmake --build --preset host && ~/.pico-sdk/cmake/v4.3.4/bin/ctest --preset host` -- expected: every offline test passes, and no `network`-labelled test runs.
- `~/.pico-sdk/cmake/v4.3.4/bin/ctest --preset host-network` -- expected: the live Spotify TLS tests pass.
- `~/.pico-sdk/cmake/v4.3.4/bin/cmake --preset pico2_w && ~/.pico-sdk/cmake/v4.3.4/bin/cmake --build --preset pico2_w` -- expected: the UF2 is built and the map check passes.
- `git status --porcelain` -- expected: only the intended source, test, doc and `certs/` changes.

**Manual checks (if no CLI):**
- On hardware with valid Wi-Fi credentials, run the last acceptance criterion. Also confirm with `ping picoloco.local` and the USB serial output. Without `config.local`, only `status=unprovisioned` lines should appear.

## Auto Run Result

**Summary:**
- **Wi-Fi.** The Pico joins Wi-Fi with the `ConfigStore` credentials whenever the SSID and password are set.
  - Joins are asynchronous; rejoins after a lost link, a failed join or a 30 s join timeout use the AD-11 backoff.
  - It answers `picoloco.local` over mDNS and prints its IP on USB, both in an `online` line and on the status line.
- **Time.** It syncs with `pool.ntp.org` once online and every 6 h after that. The first success latches "time trusted". Replies dated before 2026-11-30 are treated as failed attempts.
- **TLS.** A transport for `api.spotify.com` and `accounts.spotify.com` refuses to start before time is trusted.
  - It verifies against the two embedded roots in `certs/roots.pem` with host-name checks, using AES-128-GCM only.
  - It keeps one reusable connection per host and fails any request after 10 s.
  - The firmware compiles it but does not construct it yet; stories 1.5 and 1.6 wire it in.
- **Who made the changes.**
  - The implementation subagent built the code from the spec.
  - The step-3 matrix test audit found no tests for the Wi-Fi adapter rows. `WifiLink` was split into a Pico-only shell and a portable `WifiLinkEvents` that has host tests.
  - Those tests exposed a `WifiSupervisor` bug: a rejoin that could not start was retried on every 1 s tick with no backoff. It is fixed, with regression tests.
  - `SntpClock` loopback tests were added.
  - The step-3 subagent ran in sync mode and could not be re-engaged, so the audit fixes and the review patches were applied directly.

**Files changed:**
- Configuration and ports:
  - `src/adapters/mongoose_config.h` — `MG_ENABLE_CHACHA20 0` (AES-128-GCM only); the driver-init comment now points to `WifiLink`.
  - `src/ports/clock.hpp`, `src/adapters/platform/mongoose_clock.hpp` — monotonic clock port and its `mg_millis()` adapter.
- Core:
  - `src/core/backoff.{hpp,cpp}` — AD-11 jittered backoff from 1 s to 60 s.
  - `src/core/time_sync.{hpp,cpp}` — SNTP schedule and the trust latch.
  - `src/core/wifi_supervisor.{hpp,cpp}` — rejoin timing, including the 30 s join timeout.
  - `src/core/upstream_channel.{hpp,cpp}` — per-host connection, request and deadline policy.
  - `src/core/provisioned_config.hpp` — adds `has_wifi_credentials()`.
- Adapters:
  - `src/adapters/platform/wifi_link.{hpp,cpp}` — Pico W driver bring-up with the provisioned credentials, mDNS listener and join action.
  - `src/adapters/platform/wifi_link_events.{hpp,cpp}` — portable event handling: rejoins, READY and IP lines, mDNS gating.
  - `src/adapters/platform/sntp_clock.{hpp,cpp}` — SNTP against `pool.ntp.org`, including the plausibility floor.
  - `src/adapters/spotify/upstream_transport.{hpp,cpp}` — verified keep-alive TLS transport with the 10 s deadline.
- Firmware entry point:
  - `src/app/main.cpp` — log level INFO first; Wi-Fi only when credentials are present; 1 s SNTP poll; `ip=` on the status line.
- Trust bundle:
  - `certs/roots.pem`, `tools/gen_roots.py` — DigiCert Global Root G2 and Starfield Root CA G2, embedded into a header in the build directory.
- Build:
  - `CMakeLists.txt` — new core and adapter sources; roots-header generation, visible only to the transport.
  - `CMakePresets.json` — the `host` preset excludes `network` tests; new `host-network` preset.
- Tests:
  - `tests/CMakeLists.txt` — registers the new core tests, the offline adapter tests, the live `spotify_tls_live_test` and `tls_trust`.
  - `tests/core/{backoff,time_sync,wifi_supervisor,upstream_channel}_test.cpp`, `tests/core/boot_status_test.cpp` — core state machines and the Wi-Fi gate.
  - `tests/adapters/{wifi_link_events,sntp_clock,upstream_transport}_test.cpp` — offline adapter tests using fakes and loopback servers.
  - `tests/adapters/spotify_tls_live_test.cpp` — live TLS against both Spotify hosts (`network` label).
  - `tests/fakes/fake_clock.hpp` — settable clock for the tests.
  - `tests/tools/test_tls_trust.py` — bundle fingerprints, generator behavior, and the `skip_verification` check.
- Documentation and tracking:
  - `README.md` — Wi-Fi, mDNS and time; USB lines; Mongoose's own output; trust-bundle maintenance; the network test preset.
  - `docs/implementation-artifacts/sprint-status.yaml` — story 1-3 marked done.

**Review findings:** 46 in total (high 0, medium 10, low 22, false 13, maybe-false 1). The first verification-gap reviewer stalled and was relaunched at the user's request.
- **Patched, medium (4 entries):**
  - The live trust test now uses Mongoose's bundle path, as the firmware does.
  - New offline transport tests cover the time gate, the kNoConnection cleanup and the 10 s deadline wiring.
  - New test: an SNTP connection that cannot be created counts as a failed attempt.
  - SNTP replies dated before 2026-11-30 are treated as failed attempts.
- **Patched, low (7 entries):**
  - Test for the TLS guard against a missing host name or CA.
  - No misleading "OOM" log after a "net down" send.
  - README now describes Mongoose's own output accurately.
  - Lifetime notes added to the adapters.
  - README notes on maintaining the bundle and running the live tests.
  - Null-check in the SNTP test fixture.
  - Sprint tracking updated.
- **Deferred (1):** Wi-Fi, mDNS and time behavior on real hardware (medium, unverified).
- **Rejected, low:**
  - Reuse of a connection that is closing: the window is one poll iteration, and backoff retries.
  - Request validation: callers are internal, under the documented CRLF contract.
  - `skip_verification` regex bypasses: the live negative tests pin verification.
  - X.509 parsing in `gen_roots.py`: the fingerprints are pinned by `tls_trust`.
  - Host settings drifting from `mongoose_config.h`: the cipher setting is `static_assert`ed.
  - Status-line test: the output is cosmetic and its inputs are tested.
  - Backoff resetting on association: this is the spec's rule; a flapping AP only adds log noise.
  - Duplicated random helper.
  - TLS-only response branches: core tests pin their decisions, and there is no caller before 1.5/1.6.
  - `main.cpp` boot lines: the manual hardware check covers them.
- **Rejected, false (13):**
  - NUL bytes in credentials; out-of-memory at init; mDNS failing permanently; mDNS listener returning NULL; HEAD/304 stalls; a failed first join (reported twice).
  - Six intent divergences: AC3 is conditional; `starting` status; cipher check; Wi-Fi-only config; mDNS announcements; NFR1 measurement.
  - Each refutation is in the Review Triage Log.

**Follow-up review recommended:** true. Patched entries by verdict: high 0, medium 4, low 7. The specific risks that remain unverified:
- `SntpClock` now rewrites Mongoose's global `mg_boot_timestamp_ms` to undo an implausible reply, and the new offline transport tests set that same global themselves. Only tests written in this pass check either.
- The transport's TLS-only response branches (truncated body, unsolicited response, `Connection: close`) still have no adapter-level test.

**Verification:**
- `cmake --preset host && cmake --build --preset host && ctest --preset host` — 66/66 passed, with no `network` tests run.
- `ctest --preset host-network` — 4/4 passed against the real Spotify hosts. The untrusted-chain case fails in Mongoose's bundle lookup ("failed to find issuing CA in bundle").
- `cmake --preset pico2_w && cmake --build --preset pico2_w` — the UF2 builds (812,544 bytes) and the lwIP/mbedTLS map check finds 0 references. `arm-none-eabi-size` reports text 409,816 B and bss 15,512 B.
- Mutation checks — each of these tests fails when the code it guards is removed:
  - the new adapter tests (deadline, kNoConnection, TLS guard, SNTP floor, SNTP connect failure);
  - the `WifiSupervisor` and `WifiLinkEvents` regression tests;
  - the `SntpClock` close-without-reply test.
- The matrix test audit found every matrix row covered by tests that ran and passed.
- `git status --porcelain` — before the commit, it showed only the intended source, test, doc, `certs/` and tracking changes.

**Residual risks:**
- Nothing has run on hardware yet: Wi-Fi join and rejoin, `picoloco.local`, time sync, and the absence of credentials on USB serial all need the manual check on a Pico 2 W.
- The firmware compiles the transport but doesn't use it, so the TLS RAM and flash cost will first show up with story 1.5. Story 1.15 measures the budgets.
- The SNTP floor only rejects replies dated before 2026-11-30. A bad reply dated in the future still latches trust until the next 6 h resync.
- The live tests depend on Spotify's current DigiCert and Starfield chains and on outbound DNS and NTP.
- `MG_ENABLE_CHACHA20 0` extends the Mongoose settings that AD-1 lists, as story 1.1's extra settings did.

// Standalone MINI F54 / EntryNav2 MOST HUD & 6WB Cluster diagnostic/light-up tool.
// Usage on head unit (SSH):
//   ./f54-most-probe scan          # Query MOST Registry, FktIDs (0x000), 0x0201 GetInstance, and 0xC04 sizes
//   ./f54-most-probe draw [secs]   # Draw a test turn-right + 3-lane guidance frame, hold, then clear

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "entryevo_vmost.h"
#include "f54_most.h"
#include "f54_most_controller.h"

namespace {

std::uint64_t monotonic_ms() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count());
}

void print_hex(const std::vector<std::uint8_t>& data) {
  for (std::size_t i = 0; i < data.size(); ++i) {
    if (i > 0) std::printf(" ");
    std::printf("%02x", data[i]);
  }
}

std::vector<std::uint8_t> build_get_instance_payload(const char* ascii_name) {
  // Exact OEM apnnavc template (21 bytes for "TopFrame"):
  // [0..1]=0x1000 (SenderHandle), [2]=0x00 (UTF-16BE charset), [3..]=UTF-16BE + 00 00
  std::vector<std::uint8_t> p = {0x10, 0x00, 0x00};
  for (const char* s = ascii_name; *s != '\0'; ++s) {
    p.push_back(0x00);
    p.push_back(static_cast<std::uint8_t>(*s));
  }
  p.push_back(0x00);
  p.push_back(0x00);
  return p;
}

int run_scan() {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  std::printf("Connected to vmostd (/var/run/vmost_sockstream).\n");

  const int r1 = transport.shadow(entryevo::kRegistryFblock, 0, true);
  const int r2 = transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  const int r3 = transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceKombi, true);
  std::printf("Shadows: 02/00=%d, 82/00=%d, 82/02=%d\n", r1, r2, r3);

  const int s = transport.send(entryevo::f54_registry_request());
  std::printf("Registry 0x0a01 Get (channel=0) send rc=%d\n", s);
  if (s != 0) {
    transport.close();
    return 1;
  }

  std::uint16_t host_hud = 0;
  std::uint16_t host_kombi = 0;
  bool got_registry = false;
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && !got_registry) {
    if (transport.pump(50) != 0) {
      std::fprintf(stderr, "ERROR: pump failed: %s\n", transport.error().c_str());
      break;
    }
    entryevo::VmostMessage msg;
    while (transport.next(&msg)) {
      if (msg.fblock == entryevo::kRegistryFblock &&
          msg.function == entryevo::kRegistryFkt &&
          msg.operation == entryevo::kMostOpStatus) {
        got_registry = true;
        std::printf("Registry Status received (%u bytes):\n",
                    static_cast<unsigned>(msg.data.size()));
        const std::size_t start = (msg.data.size() % 4 == 2) ? 2 : 0;
        for (std::size_t i = start; i + 4 <= msg.data.size(); i += 4) {
          const std::uint16_t addr = static_cast<std::uint16_t>(
              (static_cast<std::uint16_t>(msg.data[i]) << 8U) | msg.data[i + 1]);
          const std::uint8_t fb = msg.data[i + 2];
          const std::uint8_t inst = msg.data[i + 3];
          if (fb == entryevo::kHudFblock || fb == 0x52 || fb == 0x02) {
            std::printf("  Addr=0x%04x  FBlock=0x%02x  Inst=0x%02x%s\n",
                        addr, fb, inst,
                        (fb == 0x82 && inst == 0x00) ? "  <-- HUD (82/00)"
                        : (fb == 0x82 && inst == 0x02) ? "  <-- KOMBI (82/02)"
                                                       : "");
          }
        }
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceHud, &host_hud);
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceKombi, &host_kombi);
      }
    }
  }

  if (!got_registry || host_hud == 0) {
    std::printf("No HUD 82/00 found.\n");
    transport.close();
    return 2;
  }

  auto send_and_wait = [&](std::uint16_t host, std::uint8_t inst,
                           std::uint16_t fkt, std::uint32_t op,
                           const std::vector<std::uint8_t>& payload,
                           const char* label) {
    entryevo::VmostMessage m;
    m.address = host;
    m.fblock = entryevo::kHudFblock;
    m.instance = inst;
    m.function = fkt;
    m.operation = op;
    m.data = payload;
    m.channel = entryevo::kMostControlChannel;
    const int rc = transport.send(m);
    if (rc != 0) {
      std::printf("  [TX-ERR] %s fkt=0x%03x op=0x%x rc=%d\n", label, fkt, op, rc);
      return;
    }
    const std::uint64_t end = monotonic_ms() + 300;
    bool got = false;
    while (monotonic_ms() < end && !got) {
      (void)transport.pump(30);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock && rx.instance == inst &&
            rx.function == fkt && rx.operation > 8) {
          std::printf("  [RX] %-20s fkt=0x%03x op=0x%x len=%u data=",
                      label, rx.function, rx.operation,
                      static_cast<unsigned>(rx.data.size()));
          print_hex(rx.data);
          std::printf("\n");
          got = true;
        }
      }
    }
    if (!got) {
      std::printf("  [TIMEOUT] %-15s fkt=0x%03x op=0x%x\n", label, fkt, op);
    }
  };

  std::printf("\n--- 1. Querying FktIDs (0x000 Get) on 82/00 @ 0x%04x ---\n", host_hud);
  send_and_wait(host_hud, entryevo::kHudInstanceHud, 0x000, entryevo::kMostOpGet, {}, "FktIDs");

  std::printf("\n--- 2. Querying 0x0201 GetInstance (op=6, channel=0) ---\n");
  const char* names[] = {
      "TopFrame", "ComingStreet", "Distance", "DistanceToJunction", "Unit",
      "GuidingIcon", "1.GuidingIcon", "2.GuidingIcon",
      "1.LaneGuidance", "2.LaneGuidance",
      "Top_Frame_11", "Coming_Road_11_1",
  };
  for (const char* name : names) {
    send_and_wait(host_hud, entryevo::kHudInstanceHud, 0x201,
                  entryevo::kMostOpStartResultAck,
                  build_get_instance_payload(name), name);
  }

  std::printf("\n--- 3. Probing 0xC04 ImageGetSize (handles 1..48 + SenderHandle test) ---\n");
  send_and_wait(host_hud, entryevo::kHudInstanceHud, 0x0c04,
                entryevo::kMostOpStartResultAck, {0x10, 0x00, 0x00, 0x05}, "C04 SH+h=5 (4B)");
  send_and_wait(host_hud, entryevo::kHudInstanceHud, 0x0c04,
                entryevo::kMostOpStartResultAck, {0x10, 0x00, 0x00, 0x1f}, "C04 SH+h=1F (4B)");
  int found_images = 0;
  for (std::uint16_t h = 1; h <= 48; ++h) {
    entryevo::VmostMessage m;
    m.address = host_hud;
    m.fblock = entryevo::kHudFblock;
    m.instance = entryevo::kHudInstanceHud;
    m.function = 0x0c04;
    m.operation = entryevo::kMostOpStartResultAck;
    m.data = {static_cast<std::uint8_t>(h >> 8), static_cast<std::uint8_t>(h)};
    m.channel = entryevo::kMostControlChannel;
    if (transport.send(m) != 0) continue;
    const std::uint64_t end = monotonic_ms() + 80;
    while (monotonic_ms() < end) {
      (void)transport.pump(15);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock && rx.instance == entryevo::kHudInstanceHud &&
            rx.function == 0x0c04 && rx.operation > 8) {
          if (rx.operation != 0x9) {
            std::printf("  [IMG] handle=0x%04x op=0x%x len=%u data=", h, rx.operation,
                        static_cast<unsigned>(rx.data.size()));
            print_hex(rx.data);
            std::printf("\n");
            ++found_images;
          }
          goto next_h;
        }
      }
    }
  next_h:;
  }
  std::printf("  (0xC04 scan 1..48 complete, valid image handles found: %d)\n", found_images);

  std::printf("\n--- 4. Testing 0x210 SetText with SenderHandle prefix on handle 2 ---\n");
  entryevo::F54MostCall t6 = entryevo::f54_text_call(2, "HI");
  std::vector<std::uint8_t> with_sh = {0x10, 0x00};
  with_sh.insert(with_sh.end(), t6.data.begin(), t6.data.end());
  send_and_wait(host_hud, entryevo::kHudInstanceHud, t6.function, 6, with_sh, "SetText SH+h=2");

  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceKombi, false);
  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.shadow(entryevo::kRegistryFblock, 0, false);
  transport.close();
  return 0;
}

int run_draw(int hold_seconds) {
  entryevo::EntryEvoVmostTransport transport;
  entryevo::F54MostController controller(transport);

  entryevo::F54DisplayFrame frame;
  frame.kind = entryevo::F54FrameKind::kGuidance;
  frame.terminal = entryevo::kHudFblock;
  frame.instance = entryevo::kHudInstanceHud;
  frame.guidance.state = entryevo::RouteState::kActive;
  frame.guidance.has_maneuver = true;
  frame.guidance.maneuver_type = 6;  // NORMAL_RIGHT
  frame.guidance.distance_m = 200;
  frame.guidance.distance_text = "200";
  frame.guidance.display_distance_unit = 1;  // "m"
  frame.guidance.road = "MINI F54 HUD TEST";
  frame.guidance.lanes = "0/1000/0;1/90/0,90;2/90/90";

  (void)controller.submit(frame);

  const std::uint64_t start = monotonic_ms();
  const std::uint64_t draw_deadline = start + 8000;
  while (!controller.failed() && !controller.drawn() &&
         monotonic_ms() < draw_deadline) {
    controller.tick(monotonic_ms());
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }

  std::printf("Phase=%d drawn=%d failed=%d HUD=0x%04x KOMBI=0x%04x reason=%s\n",
              static_cast<int>(controller.phase()), controller.drawn() ? 1 : 0,
              controller.failed() ? 1 : 0, controller.hud_host(),
              controller.kombi_host(), controller.layout().reason.c_str());

  if (controller.failed() || !controller.drawn()) {
    controller.shutdown();
    return 1;
  }

  std::printf("Holding test guidance + lane display for %d seconds...\n", hold_seconds);
  const std::uint64_t hold_until = monotonic_ms() + static_cast<std::uint64_t>(hold_seconds) * 1000;
  while (!controller.failed() && monotonic_ms() < hold_until) {
    controller.tick(monotonic_ms());
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }

  std::printf("Clearing HUD & KOMBI...\n");
  frame.kind = entryevo::F54FrameKind::kClear;
  (void)controller.submit(frame);
  const std::uint64_t clear_deadline = monotonic_ms() + 3000;
  while (!controller.failed() && controller.drawn() &&
         monotonic_ms() < clear_deadline) {
    controller.tick(monotonic_ms());
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  controller.shutdown();
  std::printf("Done.\n");
  return 0;
}

int run_probe_create() {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  (void)transport.shadow(entryevo::kRegistryFblock, 0, true);
  (void)transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  (void)transport.send(entryevo::f54_registry_request());

  std::uint16_t host_hud = 0;
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && host_hud == 0) {
    (void)transport.pump(50);
    entryevo::VmostMessage msg;
    while (transport.next(&msg)) {
      if (msg.fblock == entryevo::kRegistryFblock &&
          msg.function == entryevo::kRegistryFkt &&
          msg.operation == entryevo::kMostOpStatus) {
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceHud, &host_hud);
      }
    }
  }
  if (host_hud == 0) {
    std::printf("No HUD 82/00 found.\n");
    transport.close();
    return 2;
  }
  std::printf("HUD 82/00 @ 0x%04x\n", host_hud);

  auto call_hud = [&](std::uint16_t fkt, std::uint32_t op, std::uint32_t ch,
                      const std::vector<std::uint8_t>& payload,
                      const char* label, entryevo::VmostMessage* out_rx) -> bool {
    entryevo::VmostMessage m;
    m.address = host_hud;
    m.fblock = entryevo::kHudFblock;
    m.instance = entryevo::kHudInstanceHud;
    m.function = fkt;
    m.operation = op;
    m.data = payload;
    m.channel = ch;
    const int rc = transport.send(m);
    if (rc != 0) {
      std::printf("  [TX-ERR] %-22s fkt=0x%03x op=0x%x ch=%u rc=%d\n", label, fkt, op, ch, rc);
      return false;
    }
    const std::uint64_t end = monotonic_ms() + 500;
    while (monotonic_ms() < end) {
      (void)transport.pump(30);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock &&
            rx.instance == entryevo::kHudInstanceHud &&
            rx.function == fkt && rx.operation > 8) {
          std::printf("  [RX] %-22s fkt=0x%03x op=0x%x ch=%u len=%u data=",
                      label, rx.function, rx.operation, ch,
                      static_cast<unsigned>(rx.data.size()));
          print_hex(rx.data);
          std::printf("\n");
          if (out_rx != nullptr) *out_rx = rx;
          return rx.operation == entryevo::kMostOpResultAck ||
                 rx.operation == entryevo::kMostOpStatus;
        }
      }
    }
    std::printf("  [TIMEOUT] %-19s fkt=0x%03x op=0x%x ch=%u\n", label, fkt, op, ch);
    return false;
  };

  auto make_create = [](std::uint16_t wire_kind, const char* name) {
    std::vector<std::uint8_t> p = {
        0x10, 0x00,
        static_cast<std::uint8_t>(wire_kind >> 8),
        static_cast<std::uint8_t>(wire_kind & 0xff),
        0x00,
    };
    for (const char* s = name; *s != '\0'; ++s) {
      p.push_back(0x00);
      p.push_back(static_cast<std::uint8_t>(*s));
    }
    p.push_back(0x00);
    p.push_back(0x00);
    return p;
  };

  std::printf("\n--- A. Test 0x200 CreateInstance (op=6, channel=0) ---\n");
  entryevo::VmostMessage rx_top, rx_street, rx_dist, rx_unit, rx_icon;
  bool ok_top = call_hud(0x200, 6, 0, make_create(0x0800, "TopFrame"), "Create TopFrame", &rx_top);

  if (!ok_top) {
    std::printf("\n--- B. Test 0x300 across ch=0/1/2 & retry 0x200 ---\n");
    call_hud(0x300, 0, 0, {}, "0x300 op=0 ch=0", nullptr);
    call_hud(0x300, 2, 0, {}, "0x300 op=2 ch=0", nullptr);
    call_hud(0x300, 6, 0, {0x10, 0x00}, "0x300 op=6 ch=0", nullptr);
    call_hud(0x300, 0, 1, {}, "0x300 op=0 ch=1", nullptr);
    call_hud(0x300, 0, 2, {}, "0x300 op=0 ch=2", nullptr);
    ok_top = call_hud(0x200, 6, 0, make_create(0x0800, "TopFrame"), "Retry Create TopFrame", &rx_top);
  }

  if (ok_top && rx_top.data.size() >= 4) {
    const std::uint16_t h_top = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(rx_top.data[2]) << 8) | rx_top.data[3]);
    std::printf("  => Got TopFrame handle = 0x%04x!\n", h_top);
    call_hud(0x200, 6, 0, make_create(0x0100, "ComingStreet"), "Create ComingStreet", &rx_street);
    call_hud(0x200, 6, 0, make_create(0x0100, "Distance"), "Create Distance", &rx_dist);
    call_hud(0x200, 6, 0, make_create(0x0100, "Unit"), "Create Unit", &rx_unit);
    call_hud(0x200, 6, 0, make_create(0x0400, "1.GuidingIcon"), "Create 1.GuidingIcon", &rx_icon);

    auto get_h = [](const entryevo::VmostMessage& r) -> std::uint16_t {
      if (r.data.size() >= 4 && r.operation == entryevo::kMostOpResultAck) {
        return static_cast<std::uint16_t>((static_cast<std::uint16_t>(r.data[2]) << 8) | r.data[3]);
      }
      return 0;
    };
    const std::uint16_t h_street = get_h(rx_street);
    const std::uint16_t h_dist = get_h(rx_dist);
    const std::uint16_t h_unit = get_h(rx_unit);
    const std::uint16_t h_icon = get_h(rx_icon);

    if (h_street != 0) {
      std::vector<std::uint8_t> add = {
          static_cast<std::uint8_t>(h_top >> 8), static_cast<std::uint8_t>(h_top),
          static_cast<std::uint8_t>(h_street >> 8), static_cast<std::uint8_t>(h_street),
          0x00, 0x00, 0x03};
      call_hud(0x22b, 6, 0, add, "FrameAdd Street", nullptr);
      entryevo::F54MostCall t = entryevo::f54_text_call(h_street, "MINI F54 OK");
      call_hud(0x210, 6, 0, t.data, "SetText Street", nullptr);
    }
    if (h_dist != 0) {
      std::vector<std::uint8_t> add = {
          static_cast<std::uint8_t>(h_top >> 8), static_cast<std::uint8_t>(h_top),
          static_cast<std::uint8_t>(h_dist >> 8), static_cast<std::uint8_t>(h_dist),
          0x00, 0x00, 0x05};
      call_hud(0x22b, 6, 0, add, "FrameAdd Dist", nullptr);
      entryevo::F54MostCall t = entryevo::f54_text_call(h_dist, "200");
      call_hud(0x210, 6, 0, t.data, "SetText Dist", nullptr);
    }
    if (h_unit != 0) {
      std::vector<std::uint8_t> add = {
          static_cast<std::uint8_t>(h_top >> 8), static_cast<std::uint8_t>(h_top),
          static_cast<std::uint8_t>(h_unit >> 8), static_cast<std::uint8_t>(h_unit),
          0x00, 0x00, 0x02};
      call_hud(0x22b, 6, 0, add, "FrameAdd Unit", nullptr);
      entryevo::F54MostCall t = entryevo::f54_text_call(h_unit, "m");
      call_hud(0x210, 6, 0, t.data, "SetText Unit", nullptr);
    }
    if (h_icon != 0) {
      std::vector<std::uint8_t> add = {
          static_cast<std::uint8_t>(h_top >> 8), static_cast<std::uint8_t>(h_top),
          static_cast<std::uint8_t>(h_icon >> 8), static_cast<std::uint8_t>(h_icon),
          0x00, 0x00, 0x04};
      call_hud(0x22b, 6, 0, add, "FrameAdd Icon", nullptr);
      call_hud(0x0c04, 6, 0, {static_cast<std::uint8_t>(h_icon >> 8), static_cast<std::uint8_t>(h_icon)},
               "ImageGetSize Icon", nullptr);
    }
    entryevo::F54MostCall show = entryevo::f54_show_call(h_top, true);
    call_hud(0x204, 6, 0, show.data, "Show TopFrame", nullptr);
    std::printf("Holding 8s — CHECK HUD NOW!\n");
    std::this_thread::sleep_for(std::chrono::seconds(8));
    entryevo::F54MostCall hide = entryevo::f54_show_call(h_top, false);
    call_hud(0x204, 6, 0, hide.data, "Hide TopFrame", nullptr);
  }

  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.shadow(entryevo::kRegistryFblock, 0, false);
  transport.close();
  return 0;
}

int run_sniff(int seconds) {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  const int r1 = transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  const int r2 = transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceKombi, true);
  std::printf("Sniffing 82/00 (rc=%d) & 82/02 (rc=%d) for %d seconds...\n", r1, r2, seconds);
  std::printf("Now start or stop OEM navigation in iDrive!\n");
  std::fflush(stdout);

  const std::uint64_t end = monotonic_ms() + static_cast<std::uint64_t>(seconds) * 1000;
  int count = 0;
  while (monotonic_ms() < end) {
    if (transport.pump(50) != 0) break;
    entryevo::VmostMessage rx;
    while (transport.next(&rx)) {
      if (rx.fblock == entryevo::kHudFblock) {
        std::printf("[%3d] addr=0x%04x %02x/%02x fkt=0x%03x op=0x%x len=%u data=",
                    ++count, rx.address, rx.fblock, rx.instance,
                    rx.function, rx.operation,
                    static_cast<unsigned>(rx.data.size()));
        const std::size_t show = rx.data.size() > 64 ? 64 : rx.data.size();
        for (std::size_t i = 0; i < show; ++i) {
          if (i > 0) std::printf(" ");
          std::printf("%02x", rx.data[i]);
        }
        if (rx.data.size() > show) std::printf(" ...");
        std::printf("\n");
        std::fflush(stdout);
      }
    }
  }
  std::printf("Sniff done. Total 0x82 messages captured: %d\n", count);
  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceKombi, false);
  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.close();
  return 0;
}

int run_packetizer_test() {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  (void)transport.shadow(entryevo::kRegistryFblock, 0, true);
  (void)transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  (void)transport.send(entryevo::f54_registry_request());

  std::uint16_t host_hud = 0;
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && host_hud == 0) {
    (void)transport.pump(50);
    entryevo::VmostMessage msg;
    while (transport.next(&msg)) {
      if (msg.fblock == entryevo::kRegistryFblock &&
          msg.function == entryevo::kRegistryFkt &&
          msg.operation == entryevo::kMostOpStatus) {
        std::printf("--- All FBlocks on non-0x0100 nodes ---\n");
        const std::size_t start = (msg.data.size() % 4 == 2) ? 2 : 0;
        for (std::size_t i = start; i + 4 <= msg.data.size(); i += 4) {
          const std::uint16_t addr = static_cast<std::uint16_t>(
              (static_cast<std::uint16_t>(msg.data[i]) << 8U) | msg.data[i + 1]);
          const std::uint8_t fb = msg.data[i + 2];
          const std::uint8_t inst = msg.data[i + 3];
          if (addr != 0x0100) {
            std::printf("  Addr=0x%04x  FBlock=0x%02x  Inst=0x%02x\n", addr, fb, inst);
          }
        }
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceHud, &host_hud);
      }
    }
  }
  if (host_hud == 0) {
    std::printf("No HUD 82/00 found.\n");
    transport.close();
    return 2;
  }

  auto wrap_pkt = [](std::uint16_t inner_fkt, std::uint8_t inner_op,
                     const std::vector<std::uint8_t>& inner_payload) {
    const std::uint16_t inner_len = static_cast<std::uint16_t>(inner_payload.size());
    const std::uint16_t total_len = static_cast<std::uint16_t>(4 + inner_len);
    std::vector<std::uint8_t> out;
    out.push_back(static_cast<std::uint8_t>(total_len >> 8));
    out.push_back(static_cast<std::uint8_t>(total_len & 0xff));
    const std::uint16_t fkt_op =
        static_cast<std::uint16_t>((inner_fkt << 4) | (inner_op & 0x0f));
    out.push_back(static_cast<std::uint8_t>(fkt_op >> 8));
    out.push_back(static_cast<std::uint8_t>(fkt_op & 0xff));
    out.push_back(static_cast<std::uint8_t>(inner_len >> 8));
    out.push_back(static_cast<std::uint8_t>(inner_len & 0xff));
    out.insert(out.end(), inner_payload.begin(), inner_payload.end());
    return out;
  };

  auto send_raw = [&](std::uint16_t fkt, std::uint32_t op,
                      const std::vector<std::uint8_t>& payload,
                      const char* label) {
    entryevo::VmostMessage m;
    m.address = host_hud;
    m.fblock = entryevo::kHudFblock;
    m.instance = entryevo::kHudInstanceHud;
    m.function = fkt;
    m.operation = op;
    m.data = payload;
    m.channel = entryevo::kMostControlChannel;
    const int rc = transport.send(m);
    std::printf("  [TX] %-26s fkt=0x%03x op=0x%x len=%u rc=%d\n",
                label, fkt, op, static_cast<unsigned>(payload.size()), rc);
    const std::uint64_t end = monotonic_ms() + 600;
    int got = 0;
    while (monotonic_ms() < end) {
      (void)transport.pump(30);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock) {
          // Print EVERY 0x82 message (including op=1 Packetizer reply!)
          if (rx.function == fkt && rx.operation == op && rx.data == payload) {
            continue;  // skip exact echo of our own TX
          }
          std::printf("    [RX] addr=0x%04x %02x/%02x fkt=0x%03x op=0x%x len=%u data=",
                      rx.address, rx.fblock, rx.instance, rx.function, rx.operation,
                      static_cast<unsigned>(rx.data.size()));
          print_hex(rx.data);
          std::printf("\n");
          ++got;
        }
      }
    }
    if (got == 0) std::printf("    [NO REPLY]\n");
  };

  std::printf("\n--- Testing 0x300 op=0 & op=1 Packetizer on 82/00 @ 0x%04x ---\n", host_hud);
  send_raw(0x300, 1, {}, "0x300 op=1 (Get)");
  send_raw(0x300, 0, wrap_pkt(0x201, 6, build_get_instance_payload("TopFrame")),
           "Pkt(0x201 Get TopFrame)");
  send_raw(0x300, 0, wrap_pkt(0x0c04, 6, {0x00, 0x05}),
           "Pkt(0xC04 h=5)");
  send_raw(0x300, 0, wrap_pkt(0x210, 6, entryevo::f54_text_call(2, "MINI OK").data),
           "Pkt(0x210 Text h=2)");
  send_raw(0x300, 0, wrap_pkt(0x204, 6, {0x00, 0x01, 0x01}),
           "Pkt(0x204 Show h=1)");
  send_raw(0x300, 1, wrap_pkt(0x201, 6, build_get_instance_payload("TopFrame")),
           "0x300 op=1 Pkt(TopFrame)");

  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.shadow(entryevo::kRegistryFblock, 0, false);
  transport.close();
  return 0;
}

int run_pack_test() {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  (void)transport.shadow(entryevo::kRegistryFblock, 0, true);
  (void)transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  const int rf1 = transport.shadow(0xf1, 0x06, true);
  std::printf("Shadow 0xF1/0x06 (Packetizer Status) rc=%d\n", rf1);
  (void)transport.send(entryevo::f54_registry_request());

  std::uint16_t host_hud = 0;
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && host_hud == 0) {
    (void)transport.pump(50);
    entryevo::VmostMessage msg;
    while (transport.next(&msg)) {
      if (msg.fblock == entryevo::kRegistryFblock &&
          msg.function == entryevo::kRegistryFkt &&
          msg.operation == entryevo::kMostOpStatus) {
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceHud, &host_hud);
      }
    }
  }
  if (host_hud == 0) {
    std::printf("No HUD 82/00 found.\n");
    transport.close();
    return 2;
  }
  std::printf("HUD 82/00 @ 0x%04x — testing Packetizer (channel=2 + vmostMostPacketizerFlush)\n",
              host_hud);

  auto dump_rx = [&](int wait_ms) {
    const std::uint64_t end = monotonic_ms() + static_cast<std::uint64_t>(wait_ms);
    int got = 0;
    while (monotonic_ms() < end) {
      (void)transport.pump(30);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock || rx.fblock == 0xf1) {
          std::printf("  [RX] addr=0x%04x %02x/%02x fkt=0x%03x op=0x%x len=%u data=",
                      rx.address, rx.fblock, rx.instance, rx.function, rx.operation,
                      static_cast<unsigned>(rx.data.size()));
          print_hex(rx.data);
          std::printf("\n");
          if (rx.fblock == entryevo::kHudFblock && rx.function == 0x300 &&
              rx.data.size() >= 6) {
            const std::uint16_t total = static_cast<std::uint16_t>(
                (static_cast<std::uint16_t>(rx.data[0]) << 8) | rx.data[1]);
            if (total + 2 == rx.data.size()) {
              std::size_t off = 2;
              while (off + 4 <= rx.data.size()) {
                const std::uint16_t fkt_op = static_cast<std::uint16_t>(
                    (static_cast<std::uint16_t>(rx.data[off]) << 8) | rx.data[off + 1]);
                const std::uint16_t ilen = static_cast<std::uint16_t>(
                    (static_cast<std::uint16_t>(rx.data[off + 2]) << 8) | rx.data[off + 3]);
                off += 4;
                if (off + ilen > rx.data.size()) break;
                std::printf("    -> inner fkt=0x%03x op=0x%x len=%u data=",
                            (fkt_op >> 4) & 0xfff, fkt_op & 0xf, ilen);
                std::vector<std::uint8_t> sub(
                    rx.data.begin() + static_cast<std::ptrdiff_t>(off),
                    rx.data.begin() + static_cast<std::ptrdiff_t>(off + ilen));
                print_hex(sub);
                std::printf("\n");
                off += ilen;
              }
            }
          }
          ++got;
        }
      }
    }
    if (got == 0) std::printf("  [NO REPLY within %dms]\n", wait_ms);
  };

  auto send_pack_item = [&](std::uint16_t fkt, std::uint32_t op,
                            const std::vector<std::uint8_t>& payload,
                            const char* label) {
    entryevo::VmostMessage m;
    m.address = host_hud;
    m.fblock = entryevo::kHudFblock;
    m.instance = entryevo::kHudInstanceHud;
    m.function = fkt;
    m.operation = op;
    m.data = payload;
    m.channel = 2;
    const int rc = transport.send(m);
    std::printf("  [TX ch=2] %-22s fkt=0x%03x op=0x%x len=%u rc=%d\n",
                label, fkt, op, static_cast<unsigned>(payload.size()), rc);
  };

  std::printf("\n--- 1. Single 0x201 TopFrame on ch=2 + Flush (NO empty 0x300) ---\n");
  send_pack_item(0x201, 6, build_get_instance_payload("TopFrame"), "TopFrame");
  int frc = transport.flush_packetizer(
      host_hud, entryevo::kHudFblock, entryevo::kHudInstanceHud, 0x300, 0);
  std::printf("  [FLUSH] rc=%d\n", frc);
  dump_rx(1500);

  std::printf("\n--- 2. Packed 0x300 op=0 payload on ch=2 + Flush ---\n");
  // Wrap 0x201 TopFrame inside 0x300 op=0 AND send on ch=2 + flush
  std::vector<std::uint8_t> inner = build_get_instance_payload("TopFrame");
  const std::uint16_t ilen = static_cast<std::uint16_t>(inner.size());
  const std::uint16_t tlen = static_cast<std::uint16_t>(4 + ilen);
  std::vector<std::uint8_t> pkt = {
      static_cast<std::uint8_t>(tlen >> 8), static_cast<std::uint8_t>(tlen & 0xff),
      0x20, 0x16,  // (0x201 << 4) | 0x6
      static_cast<std::uint8_t>(ilen >> 8), static_cast<std::uint8_t>(ilen & 0xff),
  };
  pkt.insert(pkt.end(), inner.begin(), inner.end());
  send_pack_item(0x300, 0, pkt, "0x300(0x201 TopFrame)");
  frc = transport.flush_packetizer(
      host_hud, entryevo::kHudFblock, entryevo::kHudInstanceHud, 0x300, 0);
  std::printf("  [FLUSH] rc=%d\n", frc);
  dump_rx(1500);

  transport.shadow(0xf1, 0x06, false);
  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.shadow(entryevo::kRegistryFblock, 0, false);
  transport.close();
  return 0;
}

int run_pack_draw(int hold_seconds) {
  entryevo::EntryEvoVmostTransport transport;
  if (!transport.open()) {
    std::fprintf(stderr, "ERROR: failed to open vmostd: %s\n",
                 transport.error().c_str());
    return 1;
  }
  (void)transport.shadow(entryevo::kRegistryFblock, 0, true);
  (void)transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, true);
  (void)transport.shadow(0xf1, 0x06, true);
  (void)transport.send(entryevo::f54_registry_request());

  std::uint16_t host_hud = 0;
  const std::uint64_t deadline = monotonic_ms() + 3000;
  while (monotonic_ms() < deadline && host_hud == 0) {
    (void)transport.pump(50);
    entryevo::VmostMessage msg;
    while (transport.next(&msg)) {
      if (msg.fblock == entryevo::kRegistryFblock &&
          msg.function == entryevo::kRegistryFkt &&
          msg.operation == entryevo::kMostOpStatus) {
        (void)entryevo::f54_registry_find_fblock(
            msg.data.data(), msg.data.size(), entryevo::kHudFblock,
            entryevo::kHudInstanceHud, &host_hud);
      }
    }
  }
  if (host_hud == 0) {
    std::printf("No HUD 82/00 found.\n");
    transport.close();
    return 2;
  }

  auto send_batch = [&](const std::vector<entryevo::F54MostCall>& calls,
                        const char* tag) {
    std::printf("Sending %u calls (%s) on ch=2 -> 82/00 @ 0x%04x...\n",
                static_cast<unsigned>(calls.size()), tag, host_hud);
    for (const entryevo::F54MostCall& c : calls) {
      entryevo::VmostMessage m;
      m.address = host_hud;
      m.fblock = entryevo::kHudFblock;
      m.instance = entryevo::kHudInstanceHud;
      m.function = c.function;
      m.operation = c.operation;
      m.data = c.data;
      m.channel = 2;
      const int rc = transport.send(m);
      if (rc != 0) {
        std::printf("  [TX-ERR] fkt=0x%03x op=0x%x rc=%d\n", c.function, c.operation, rc);
      }
    }
    const int frc = transport.flush_packetizer(
        host_hud, entryevo::kHudFblock, entryevo::kHudInstanceHud, 0x300, 0);
    std::printf("  [FLUSH] vmostMostPacketizerFlush rc=%d\n", frc);
  };

  auto pump_print = [&](int ms) {
    const std::uint64_t end = monotonic_ms() + static_cast<std::uint64_t>(ms);
    while (monotonic_ms() < end) {
      (void)transport.pump(40);
      entryevo::VmostMessage rx;
      while (transport.next(&rx)) {
        if (rx.fblock == entryevo::kHudFblock || rx.fblock == 0xf1) {
          std::printf("  [RX] addr=0x%04x %02x/%02x fkt=0x%03x op=0x%x len=%u data=",
                      rx.address, rx.fblock, rx.instance, rx.function, rx.operation,
                      static_cast<unsigned>(rx.data.size()));
          print_hex(rx.data);
          std::printf("\n");
        }
      }
    }
  };

  entryevo::F54DisplayFrame frame;
  frame.kind = entryevo::F54FrameKind::kGuidance;
  frame.terminal = entryevo::kHudFblock;
  frame.instance = entryevo::kHudInstanceHud;
  frame.handles = entryevo::f54_default_handles();
  frame.picture_box = entryevo::f54_default_picture_box();
  frame.guidance.state = entryevo::RouteState::kActive;
  frame.guidance.has_maneuver = true;
  frame.guidance.maneuver_type = 6;
  frame.guidance.distance_m = 200;
  frame.guidance.distance_text = "200";
  frame.guidance.display_distance_unit = 1;
  frame.guidance.road = "MINI F54 OK";
  frame.guidance.lanes = "0/1000/0;1/90/0,90;2/90/90";

  std::uint16_t next_buf = 0;
  const std::vector<entryevo::F54MostCall> draw_calls =
      entryevo::f54_draw_frame_calls(frame, 0, &next_buf, 120, 72);
  send_batch(draw_calls, "DRAW right-turn + 3-lane");
  std::printf("Holding for %d seconds — CHECK HUD NOW!\n", hold_seconds);
  std::fflush(stdout);
  pump_print(hold_seconds * 1000);

  const std::vector<entryevo::F54MostCall> clear_calls =
      entryevo::f54_clear_frame_calls(frame.handles, next_buf);
  send_batch(clear_calls, "CLEAR");
  pump_print(600);

  transport.shadow(0xf1, 0x06, false);
  transport.shadow(entryevo::kHudFblock, entryevo::kHudInstanceHud, false);
  transport.shadow(entryevo::kRegistryFblock, 0, false);
  transport.close();
  std::printf("Done.\n");
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && std::strcmp(argv[1], "scan") == 0) {
    return run_scan();
  }
  if (argc >= 2 && std::strcmp(argv[1], "create") == 0) {
    return run_probe_create();
  }
  if (argc >= 2 && std::strcmp(argv[1], "pkt") == 0) {
    return run_packetizer_test();
  }
  if (argc >= 2 && std::strcmp(argv[1], "pack") == 0) {
    return run_pack_test();
  }
  if (argc >= 2 && std::strcmp(argv[1], "pack-draw") == 0) {
    int seconds = 10;
    if (argc >= 3) {
      const int parsed = std::atoi(argv[2]);
      if (parsed > 0 && parsed <= 60) seconds = parsed;
    }
    return run_pack_draw(seconds);
  }
  if (argc >= 2 && std::strcmp(argv[1], "sniff") == 0) {
    int seconds = 25;
    if (argc >= 3) {
      const int parsed = std::atoi(argv[2]);
      if (parsed > 0 && parsed <= 120) seconds = parsed;
    }
    return run_sniff(seconds);
  }
  if (argc >= 2 && std::strcmp(argv[1], "draw") == 0) {
    int seconds = 8;
    if (argc >= 3) {
      const int parsed = std::atoi(argv[2]);
      if (parsed > 0 && parsed <= 60) seconds = parsed;
    }
    return run_draw(seconds);
  }
  std::printf("Usage:\n");
  std::printf("  %s scan              # Query MOST Registry, FktIDs, 0x0201 handles, 0xC04 sizes\n", argv[0]);
  std::printf("  %s create            # Test 0x200 CreateInstance + light up HUD directly\n", argv[0]);
  std::printf("  %s pkt               # List all 0x0101 FBlocks & test 0x300 op=0 Packetizer\n", argv[0]);
  std::printf("  %s pack              # Test apnl6 channel=2 + vmostMostPacketizerFlush\n", argv[0]);
  std::printf("  %s pack-draw [secs]  # Draw right-turn + 3-lane via ch=2 + Flush!\n", argv[0]);
  std::printf("  %s sniff [secs]      # Capture live OEM navigation 0x82 traffic\n", argv[0]);
  std::printf("  %s draw [secs]       # Draw test turn-right + 3-lane guidance, hold, clear\n", argv[0]);
  return 0;
}

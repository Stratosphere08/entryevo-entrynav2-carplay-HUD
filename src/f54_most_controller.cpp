// Deterministic MOST HUD + 6WB controller for MINI F54 EntryNav2.
// Car-verified on 2022 MINI F54 EntryNav2 (vmostd + apnl6 protocol):
//   - Registry lookup (0x02/00 0x0a01): channel = 0 (Control)
//   - HUDTerminal (0x82/00, optional 0x82/02): channel = 2 (MOST Packetizer),
//     op = 6 (StartResultAck), flushed atomically via
//     vmostMostPacketizerFlush(host, 0x82, inst, 0x0300, 0).

#include "f54_most_controller.h"

#include <cstring>

namespace entryevo {
namespace {

const std::uint64_t kProbeTimeoutMs = 400;
const std::uint64_t kBatchAckTimeoutMs = 1500;
const std::uint64_t kLookupTimeoutMs = 1500;
const unsigned kLookupMaxTries = 3;
const std::uint64_t kMinBatchGapMs = 80;
const std::uint64_t kKeepaliveMs = 12000;
const std::uint64_t kOemHoldMs = 15000;
const std::uint64_t kEchoWindowMs = 3000;
const unsigned kMissedLimit = 5;

bool drawing_function(std::uint16_t function) {
  return (function >= 0x0200 && function <= 0x022b) ||
         (function >= 0x0c03 && function <= 0x0c09);
}

VmostMessage make_packetizer_message(std::uint16_t host, std::uint8_t instance,
                                     const F54MostCall& call) {
  VmostMessage message;
  message.address = host;
  message.fblock = kHudFblock;
  message.instance = instance;
  message.function = call.function;
  message.operation = call.operation;
  message.data = call.data;
  message.channel = kMostPacketizerChannel;
  return message;
}

}  // namespace

bool f54_same_guidance(const F54DisplayFrame& a, const F54DisplayFrame& b) {
  return a.kind == b.kind && a.terminal == b.terminal &&
         a.instance == b.instance &&
         a.guidance.maneuver_type == b.guidance.maneuver_type &&
         a.guidance.distance_text == b.guidance.distance_text &&
         a.guidance.display_distance_unit == b.guidance.display_distance_unit &&
         a.guidance.road == b.guidance.road &&
         a.guidance.lanes == b.guidance.lanes &&
         a.guidance.junction_type == b.guidance.junction_type &&
         a.guidance.exit_angle == b.guidance.exit_angle &&
         a.guidance.junction_angles == b.guidance.junction_angles &&
         f54_approach_level(a.guidance) == f54_approach_level(b.guidance);
}

F54MostController::F54MostController(VmostTransport& transport)
    : transport_(transport) {
  terminals_[0].instance = kHudInstanceHud;
  terminals_[0].handles = f54_default_handles();
  terminals_[0].picture_box = f54_default_picture_box();

  terminals_[1].instance = kHudInstanceKombi;
  terminals_[1].handles = f54_default_handles();
  terminals_[1].picture_box = f54_default_picture_box();
}

int F54MostController::terminal_slot(std::uint8_t instance) const {
  if (instance == kHudInstanceHud) return 0;
  if (instance == kHudInstanceKombi) return 1;
  return -1;
}

bool F54MostController::submit(const F54DisplayFrame& frame) {
  if (stopped_ || frame.terminal != kHudFblock ||
      (frame.kind != F54FrameKind::kGuidance &&
       frame.kind != F54FrameKind::kClear)) {
    return false;
  }
  if (frame.kind == F54FrameKind::kClear) {
    // Allow startup kClear probe in kIdle and always honor explicit kClear
    // when we have ever drawn on this session (guards against missed clears).
    if (phase_ != F54MostPhase::kIdle && !drawn_ && last_send_at_ == 0 &&
        !have_pending_ && batch_ != Batch::kDraw) {
      return true;
    }
  } else if (drawn_ && !have_pending_ && batch_ == Batch::kNone &&
             f54_same_guidance(last_frame_, frame)) {
    return true;
  }
  pending_ = frame;
  have_pending_ = true;
  return true;
}

void F54MostController::start_lookup(std::uint64_t now_ms) {
  if (!transport_.open()) {
    layout_.reason = "MOST open failed: " + transport_.error();
    stop();
    return;
  }
  if (!shadowed_) {
    int rc = transport_.shadow(kRegistryFblock, 0, true);
    if (rc != 0) {
      layout_.reason = "registry shadow rc=" + std::to_string(rc);
      stop();
      return;
    }
    rc = transport_.shadow(kHudFblock, kHudInstanceHud, true);
    if (rc != 0) {
      layout_.reason = "HUDTerminal 82/00 shadow rc=" + std::to_string(rc);
      stop();
      return;
    }
    // Best-effort shadows for 6WB cluster (82/02) and Packetizer status (0xF1/0x06).
    (void)transport_.shadow(kHudFblock, kHudInstanceKombi, true);
    (void)transport_.shadow(0xf1, 0x06, true);
    shadowed_ = true;
  }
  const int rc = transport_.send(f54_registry_request());
  if (rc != 0) {
    layout_.reason = "registry request rc=" + std::to_string(rc);
    stop();
    return;
  }
  registry_received_ = false;
  lookup_at_ = now_ms;
  ++lookup_tries_;
  phase_ = F54MostPhase::kLookup;
  layout_.reason = "waiting for HUDTerminal 82/00 & 82/02 registry answer";
}

bool F54MostController::send_packetizer_batch(
    const TerminalState& term, const std::vector<F54MostCall>& calls,
    std::uint64_t now_ms) {
  if (calls.empty()) return true;
  for (const F54MostCall& c : calls) {
    const int rc = transport_.send(
        make_packetizer_message(term.host, term.instance, c));
    if (rc != 0) {
      layout_.reason = "vmostMostMsgSend(ch=2) rc=" + std::to_string(rc);
      return false;
    }
    if (recent_.size() >= 64) recent_.pop_front();
    recent_.push_back(RecentCall(term.instance, c, now_ms));
  }
  const int frc = transport_.flush_packetizer(
      term.host, kHudFblock, term.instance, 0x0300, 0);
  if (frc != 0) {
    layout_.reason = "vmostMostPacketizerFlush rc=" + std::to_string(frc);
    return false;
  }
  return true;
}

void F54MostController::start_probe(std::uint64_t now_ms) {
  batch_ = Batch::kProbe;
  batch_ack_ = false;
  batch_complete_ = false;
  batch_refused_ = false;
  batch_sent_at_ = now_ms;
  last_send_at_ = now_ms;

  for (int i = 0; i < 2; ++i) {
    const TerminalState& t = terminals_[i];
    if (!t.present) continue;
    std::vector<F54MostCall> probe_calls;
    probe_calls.push_back(f54_image_get_size_call(t.handles.picture_a, false));
    if (!send_packetizer_batch(t, probe_calls, now_ms)) {
      stop();
      return;
    }
  }
  phase_ = F54MostPhase::kProbe;
  layout_.reason = "probing HUDTerminal buffer size via Packetizer 0xC04";
}

void F54MostController::finish_probe() {
  const TerminalState& primary =
      terminals_[0].present ? terminals_[0] : terminals_[1];
  layout_.profile = (primary.canvas_width <= 140 && primary.canvas_height <= 90)
                        ? F54HudProfile::kMiniF54
                        : F54HudProfile::kGenericFseries;
  layout_.handles = primary.handles;
  layout_.picture_box = primary.picture_box;
  layout_.output_enabled = true;
  layout_.reason =
      std::string("MOST Packetizer HUDTerminal ready (") +
      (terminals_[0].present ? "82/00" : "") +
      (terminals_[0].present && terminals_[1].present ? " + " : "") +
      (terminals_[1].present ? "82/02" : "") + ", " +
      std::to_string(primary.canvas_width) + "x" +
      std::to_string(primary.canvas_height) + ")";
  batch_ = Batch::kNone;
  phase_ = F54MostPhase::kReady;
}

void F54MostController::start_draw(const F54DisplayFrame& frame,
                                   std::uint64_t now_ms) {
  batch_ = Batch::kDraw;
  batch_ack_ = false;
  batch_complete_ = false;
  batch_refused_ = false;
  batch_sent_at_ = now_ms;
  last_send_at_ = now_ms;
  active_frame_ = frame;

  for (int i = 0; i < 2; ++i) {
    TerminalState& t = terminals_[i];
    if (!t.present) continue;
    F54DisplayFrame per_term = frame;
    per_term.instance = t.instance;
    per_term.handles = t.handles;
    per_term.picture_box = t.picture_box;
    std::uint16_t next_buf = t.visible_buffer;
    const std::vector<F54MostCall> calls = f54_draw_frame_calls(
        per_term, t.visible_buffer, &next_buf, t.canvas_width, t.canvas_height);
    t.next_visible_buffer = next_buf;
    if (!send_packetizer_batch(t, calls, now_ms)) {
      stop();
      return;
    }
  }
}

void F54MostController::start_clear(std::uint64_t now_ms) {
  batch_ = Batch::kClear;
  batch_ack_ = false;
  batch_complete_ = false;
  batch_refused_ = false;
  batch_sent_at_ = now_ms;
  last_send_at_ = now_ms;
  active_frame_ = pending_;

  for (int i = 0; i < 2; ++i) {
    TerminalState& t = terminals_[i];
    if (!t.present) continue;
    t.next_visible_buffer = 0;
    const std::vector<F54MostCall> calls =
        f54_clear_frame_calls(t.handles, t.visible_buffer);
    if (!send_packetizer_batch(t, calls, now_ms)) {
      stop();
      return;
    }
  }
}

void F54MostController::start_keepalive(std::uint64_t now_ms) {
  batch_ = Batch::kKeepalive;
  batch_ack_ = false;
  batch_complete_ = false;
  batch_refused_ = false;
  batch_sent_at_ = now_ms;
  last_send_at_ = now_ms;

  for (int i = 0; i < 2; ++i) {
    const TerminalState& t = terminals_[i];
    if (!t.present || t.handles.frame == 0) continue;
    F54MostCall vis;
    vis.function = kHudSetVisibility;
    vis.operation = kMostOpStartResultAck;
    vis.data.push_back(static_cast<std::uint8_t>((t.handles.frame >> 8U) & 0xffU));
    vis.data.push_back(static_cast<std::uint8_t>(t.handles.frame & 0xffU));
    vis.data.push_back(1U);
    std::vector<F54MostCall> calls;
    calls.push_back(vis);
    if (!send_packetizer_batch(t, calls, now_ms)) {
      stop();
      return;
    }
  }
}

void F54MostController::on_message(const VmostMessage& message,
                                   std::uint64_t now_ms) {
  if (message.fblock == kRegistryFblock && message.function == kRegistryFkt &&
      message.operation == kMostOpStatus && phase_ == F54MostPhase::kLookup) {
    std::uint16_t host0 = 0;
    std::uint16_t host2 = 0;
    terminals_[0].present = f54_registry_find_fblock(
        message.data.data(), message.data.size(), kHudFblock, kHudInstanceHud,
        &host0);
    terminals_[0].host = host0;
    terminals_[1].present = f54_registry_find_fblock(
        message.data.data(), message.data.size(), kHudFblock, kHudInstanceKombi,
        &host2);
    terminals_[1].host = host2;
    registry_received_ = true;
    return;
  }

  // Packetizer status events on 0xF1/0x06:
  //   fkt=0x001: TxStatusSts (data[0]==1 => delivered)
  //   fkt=0x005: RxCompleteSts (all responses in this burst received)
  if (message.fblock == 0xf1 && message.instance == 0x06 &&
      batch_ != Batch::kNone) {
    if (message.function == 0x001 && !message.data.empty() &&
        message.data[0] == 0x01) {
      batch_ack_ = true;
      if (batch_ == Batch::kClear || batch_ == Batch::kKeepalive) {
        batch_complete_ = true;
      }
    } else if (message.function == 0x005) {
      batch_ack_ = true;
      batch_complete_ = true;
    }
    return;
  }

  if (message.fblock != kHudFblock) return;
  const int slot = terminal_slot(message.instance);
  if (slot < 0) return;
  TerminalState& term = terminals_[slot];

  // Passive OEM handle learning on CreateInstance (0x200) & FrameAddItem (0x22B).
  if (message.operation == kMostOpResultAck) {
    if (message.function == kHudCreateInstance) {
      term.learner.on_create_instance(message.data.data(), message.data.size());
    } else if (message.function == kHudFrameAddItem) {
      if (term.learner.on_frame_add_item(message.data.data(),
                                         message.data.size())) {
        term.handles = term.learner.handles();
      }
    }
  }

  // ImageGetSize (0xC04) answer.
  if (message.function == kHudImageGetSize &&
      (message.operation == kMostOpResultAck ||
       message.operation == kMostOpStatus)) {
    F54ImageSize sz;
    if (f54_parse_image_size(message.data.data(), message.data.size(), &sz) &&
        sz.width >= 60 && sz.height >= 40) {
      term.canvas_width = sz.width;
      term.canvas_height = sz.height;
      term.picture_box = f54_fit_picture_box(sz.width, sz.height);
      term.size_measured = true;
    }
  }

  // Detect OEM navigation drawing so CarPlay yields politely.
  if (message.operation <= 8) {
    if (drawing_function(message.function) && !ours(message, now_ms)) {
      foreign_until_ = now_ms + kOemHoldMs;
    }
    return;
  }

  if (batch_ == Batch::kNone) return;

  if (message.operation == kMostOpResultAck ||
      message.operation == kMostOpStatus ||
      message.operation == kMostOpProcessingAck) {
    batch_ack_ = true;
    // The final call of a draw/clear batch is 0x204 SetVisibility on frame.
    if (message.function == kHudSetVisibility && message.data.size() >= 2) {
      const std::uint16_t h = static_cast<std::uint16_t>(
          (static_cast<std::uint16_t>(message.data[0]) << 8U) |
          message.data[1]);
      if (h == term.handles.frame) {
        batch_complete_ = true;
      }
    } else if (batch_ == Batch::kProbe && message.function == kHudImageGetSize) {
      batch_complete_ = true;
    }
  } else if (message.operation == kMostOpErrorAck ||
             message.operation == kMostOpError) {
    if (batch_ != Batch::kProbe) {
      batch_refused_ = true;
    }
  }
}

bool F54MostController::ours(const VmostMessage& message,
                             std::uint64_t now_ms) const {
  for (const RecentCall& recent : recent_) {
    if (now_ms >= recent.at && now_ms - recent.at <= kEchoWindowMs &&
        recent.instance == message.instance &&
        recent.call.function == message.function &&
        recent.call.data.size() == message.data.size() &&
        (message.data.empty() ||
         std::memcmp(recent.call.data.data(), message.data.data(),
                     message.data.size()) == 0)) {
      return true;
    }
  }
  return false;
}

void F54MostController::finish_batch() {
  const Batch completed = batch_;
  batch_ = Batch::kNone;

  if (completed == Batch::kProbe) {
    finish_probe();
    return;
  }

  if (batch_refused_) {
    batch_refused_ = false;
    if (completed == Batch::kKeepalive || completed == Batch::kClear) {
      // HUD may be retracting or entering standby; drop drawn state so the
      // next active navigation update redraws cleanly after wake-up.
      drawn_ = false;
      missed_ = 0;
      for (int i = 0; i < 2; ++i) {
        if (terminals_[i].present) terminals_[i].visible_buffer = 0;
      }
      return;
    }
    layout_.reason = "MOST HUDTerminal refused Packetizer batch";
    stop();
    return;
  }

  if (!batch_ack_) {
    if (completed == Batch::kKeepalive) {
      if (++missed_ >= 3) {
        // HUD/MOST likely powered down while user left car without ending
        // navigation; stop keepalive polling and force redraw on reconnect.
        drawn_ = false;
        missed_ = 0;
        for (int i = 0; i < 2; ++i) {
          if (terminals_[i].present) terminals_[i].visible_buffer = 0;
        }
      }
      return;
    }
    if (++missed_ >= kMissedLimit) {
      layout_.reason = "MOST HUDTerminal did not answer 5 consecutive batches";
      stop();
    }
    return;
  }

  missed_ = 0;
  if (completed == Batch::kDraw) {
    drawn_ = true;
    last_frame_ = active_frame_;
    for (int i = 0; i < 2; ++i) {
      if (terminals_[i].present) {
        terminals_[i].visible_buffer = terminals_[i].next_visible_buffer;
      }
    }
  } else if (completed == Batch::kClear) {
    drawn_ = false;
    for (int i = 0; i < 2; ++i) {
      if (terminals_[i].present) {
        terminals_[i].visible_buffer = 0;
      }
    }
  }
}

void F54MostController::tick(std::uint64_t now_ms) {
  now_ = now_ms;
  if (stopped_) return;

  if (phase_ != F54MostPhase::kIdle) {
    if (transport_.pump(0) != 0) {
      layout_.reason = "MOST pump failed: " + transport_.error();
      stop();
      return;
    }
    VmostMessage incoming;
    while (transport_.next(&incoming)) {
      on_message(incoming, now_ms);
    }
  }

  if (batch_ != Batch::kNone) {
    const std::uint64_t timeout =
        (batch_ == Batch::kProbe) ? kProbeTimeoutMs : kBatchAckTimeoutMs;
    if (batch_complete_ || batch_refused_ ||
        (now_ms - batch_sent_at_ >= timeout)) {
      finish_batch();
    }
    if (stopped_ || batch_ != Batch::kNone) return;
  }

  switch (phase_) {
    case F54MostPhase::kIdle:
      if (have_pending_) {
        if (pending_.kind == F54FrameKind::kClear) {
          have_pending_ = false;
        }
        start_lookup(now_ms);
      }
      break;

    case F54MostPhase::kLookup:
      if (registry_received_) {
        if (!terminals_[0].present && !terminals_[1].present) {
          layout_.reason = "HUDTerminal 82/00 and 82/02 absent from MOST registry";
          stop();
        } else {
          start_probe(now_ms);
        }
      } else if (now_ms - lookup_at_ >= kLookupTimeoutMs) {
        if (lookup_tries_ >= kLookupMaxTries) {
          layout_.reason = "MOST registry did not answer after 3 attempts";
          stop();
        } else {
          start_lookup(now_ms);
        }
      }
      break;

    case F54MostPhase::kProbe:
      break;

    case F54MostPhase::kReady:
      if (!have_pending_) {
        if (drawn_ && now_ms >= foreign_until_ && last_send_at_ != 0 &&
            now_ms - last_send_at_ >= kKeepaliveMs) {
          start_keepalive(now_ms);
        }
        break;
      }
      if (last_send_at_ != 0 && now_ms - last_send_at_ < kMinBatchGapMs) break;
      if (now_ms < foreign_until_ && pending_.kind == F54FrameKind::kGuidance) {
        break;
      }
      have_pending_ = false;
      if (pending_.kind == F54FrameKind::kClear) {
        if (drawn_ || last_send_at_ != 0) start_clear(now_ms);
      } else {
        start_draw(pending_, now_ms);
      }
      break;

    case F54MostPhase::kStopped:
      break;
  }
}

void F54MostController::shutdown() {
  if (stopped_) return;
  if (shadowed_) {
    (void)transport_.shadow(0xf1, 0x06, false);
    (void)transport_.shadow(kHudFblock, kHudInstanceKombi, false);
    (void)transport_.shadow(kHudFblock, kHudInstanceHud, false);
    (void)transport_.shadow(kRegistryFblock, 0, false);
    shadowed_ = false;
  }
  transport_.close();
  batch_ = Batch::kNone;
  stopped_ = true;
  phase_ = F54MostPhase::kStopped;
}

void F54MostController::stop() {
  shutdown();
}

}  // namespace entryevo

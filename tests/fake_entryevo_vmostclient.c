// Host-only libvmostclient ABI stand-in. No vehicle code or upstream installer.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef void (*callback_t)(void*, void*);
struct out_message {
  uint16_t address;
  uint8_t fblock, instance;
  uint16_t function, reserved;
  uint32_t operation;
  uint16_t length, reserved2;
  const uint8_t* data;
  uint32_t channel;
};
static callback_t callback;
static void* user;
static int descriptors[2] = {-1, -1};

static void record(const char* operation, const struct out_message* message,
                   uint8_t fblock, uint8_t instance) {
  const char* const path = getenv("ENTRYEVO_FAKE_VMOST_LOG");
  FILE* const file = path != NULL ? fopen(path, "a") : NULL;
  if (file == NULL) return;
  if (message != NULL) {
    fprintf(file, "%s %04x %02x %02x %04x %u %u %u", operation,
            message->address, message->fblock, message->instance,
            message->function, message->operation, message->length,
            message->channel);
    for (unsigned i = 0; i < message->length; ++i) {
      fprintf(file, " %02x", message->data[i]);
    }
  } else {
    fprintf(file, "%s %02x %02x", operation, fblock, instance);
  }
  fputc('\n', file);
  fclose(file);
}

int vmostConnect(callback_t cb, void* context, int flags) {
  (void)flags;
  const char* const forced = getenv("ENTRYEVO_FAKE_CONNECT_RC");
  if (forced != NULL) return atoi(forced);
  if (callback != NULL) return 27;
  callback = cb;
  user = context;
  if (pipe(descriptors) != 0) return -1;
  return write(descriptors[1], "x", 1) == 1 ? 0 : -1;
}
int vmostFblockShadowRegister(uint8_t fblock, uint8_t instance) {
  record("register", NULL, fblock, instance);
  return 0;
}
int vmostFblockShadowDeregister(uint8_t fblock, uint8_t instance) {
  record("deregister", NULL, fblock, instance);
  return 0;
}
int vmostFileDescriptorGet(int* fd) {
  if (fd == NULL) return -1;
  *fd = descriptors[0];
  return 0;
}
int vmostMostMsgSend(void* raw) {
  record("send", (const struct out_message*)raw, 0, 0);
  return 0;
}
int vmostProcessMessages(void) {
  if (getenv("ENTRYEVO_FAKE_VMOST_EVENT") != NULL && callback != NULL) {
    static const uint8_t data[] = {0, 5, 1};
    struct out_message event;
    memset(&event, 0, sizeof(event));
    event.address = 0x1234;
    event.fblock = 0x82;
    event.function = 0x0c04;
    event.operation = 0x0d;
    event.length = sizeof(data);
    event.data = data;
    callback(&event, user);
  }
  char bytes[8];
  return read(descriptors[0], bytes, sizeof(bytes)) < 0 ? -1 : 0;
}
int vmostDisconnect(void) {
  if (descriptors[0] >= 0) close(descriptors[0]);
  if (descriptors[1] >= 0) close(descriptors[1]);
  descriptors[0] = descriptors[1] = -1;
  callback = NULL;
  user = NULL;
  record("disconnect", NULL, 0, 0);
  return 0;
}

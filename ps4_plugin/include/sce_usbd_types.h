#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Exact x86_64 OrbisOS libSceUsbd ABI (matches libusb-1.0 layout used by Sony's libSceUsbd.sprx).

struct SceUsbdDevice;
struct SceUsbdDeviceHandle;

enum SceUsbdError : int32_t {
    SCE_USBD_OK                  = 0,
    SCE_USBD_ERROR_IO            = static_cast<int32_t>(0x80240001u),
    SCE_USBD_ERROR_INVALID_ARG   = static_cast<int32_t>(0x80240002u),
    SCE_USBD_ERROR_ACCESS        = static_cast<int32_t>(0x80240003u),
    SCE_USBD_ERROR_NO_DEVICE     = static_cast<int32_t>(0x80240004u),
    SCE_USBD_ERROR_NOT_FOUND     = static_cast<int32_t>(0x80240005u),
    SCE_USBD_ERROR_BUSY          = static_cast<int32_t>(0x80240006u),
    SCE_USBD_ERROR_TIMEOUT       = static_cast<int32_t>(0x80240007u),
    SCE_USBD_ERROR_OVERFLOW      = static_cast<int32_t>(0x80240008u),
    SCE_USBD_ERROR_PIPE          = static_cast<int32_t>(0x80240009u),
    SCE_USBD_ERROR_INTERRUPTED   = static_cast<int32_t>(0x8024000Au),
    SCE_USBD_ERROR_NO_MEM        = static_cast<int32_t>(0x8024000Bu),
    SCE_USBD_ERROR_NOT_SUPPORTED = static_cast<int32_t>(0x8024000Cu),
    SCE_USBD_ERROR_OTHER         = static_cast<int32_t>(0x802400FFu),
};

enum SceUsbdSpeed : int32_t {
    SCE_USBD_SPEED_UNKNOWN = 0,
    SCE_USBD_SPEED_LOW     = 1,
    SCE_USBD_SPEED_FULL    = 2,
    SCE_USBD_SPEED_HIGH    = 3,
    SCE_USBD_SPEED_SUPER   = 4,
};

enum SceUsbdTransferStatus : int32_t {
    SCE_USBD_TRANSFER_COMPLETED = 0,
    SCE_USBD_TRANSFER_ERROR     = 1,
    SCE_USBD_TRANSFER_TIMED_OUT = 2,
    SCE_USBD_TRANSFER_CANCELLED = 3,
    SCE_USBD_TRANSFER_STALL     = 4,
    SCE_USBD_TRANSFER_NO_DEVICE = 5,
    SCE_USBD_TRANSFER_OVERFLOW  = 6,
};

enum SceUsbdTransferType : uint8_t {
    SCE_USBD_TRANSFER_TYPE_CONTROL     = 0,
    SCE_USBD_TRANSFER_TYPE_ISOCHRONOUS = 1,
    SCE_USBD_TRANSFER_TYPE_BULK        = 2,
    SCE_USBD_TRANSFER_TYPE_INTERRUPT   = 3,
};

enum SceUsbdTransferFlags : uint8_t {
    SCE_USBD_TRANSFER_SHORT_NOT_OK    = 1 << 0,
    SCE_USBD_TRANSFER_FREE_BUFFER     = 1 << 1,
    SCE_USBD_TRANSFER_FREE_TRANSFER   = 1 << 2,
    SCE_USBD_TRANSFER_ADD_ZERO_PACKET = 1 << 3,
};

struct SceUsbdDeviceDescriptor {
    uint8_t  bLength;
    uint8_t  bDescriptorType;
    uint16_t bcdUSB;
    uint8_t  bDeviceClass;
    uint8_t  bDeviceSubClass;
    uint8_t  bDeviceProtocol;
    uint8_t  bMaxPacketSize0;
    uint16_t idVendor;
    uint16_t idProduct;
    uint16_t bcdDevice;
    uint8_t  iManufacturer;
    uint8_t  iProduct;
    uint8_t  iSerialNumber;
    uint8_t  bNumConfigurations;
};

struct SceUsbdEndpointDescriptor {
    uint8_t        bLength;
    uint8_t        bDescriptorType;
    uint8_t        bEndpointAddress;
    uint8_t        bmAttributes;
    uint16_t       wMaxPacketSize;
    uint8_t        bInterval;
    uint8_t        bRefresh;
    uint8_t        bSynchAddress;
    const uint8_t* extra;
    int32_t        extra_length;
};

struct SceUsbdInterfaceDescriptor {
    uint8_t                          bLength;
    uint8_t                          bDescriptorType;
    uint8_t                          bInterfaceNumber;
    uint8_t                          bAlternateSetting;
    uint8_t                          bNumEndpoints;
    uint8_t                          bInterfaceClass;
    uint8_t                          bInterfaceSubClass;
    uint8_t                          bInterfaceProtocol;
    uint8_t                          iInterface;
    const SceUsbdEndpointDescriptor* endpoint;
    const uint8_t*                   extra;
    int32_t                          extra_length;
};

struct SceUsbdInterface {
    const SceUsbdInterfaceDescriptor* altsetting;
    int32_t                           num_altsetting;
};

struct SceUsbdConfigDescriptor {
    uint8_t                 bLength;
    uint8_t                 bDescriptorType;
    uint16_t                wTotalLength;
    uint8_t                 bNumInterfaces;
    uint8_t                 bConfigurationValue;
    uint8_t                 iConfiguration;
    uint8_t                 bmAttributes;
    uint8_t                 MaxPower;
    const SceUsbdInterface* interface;
    const uint8_t*          extra;
    int32_t                 extra_length;
};

struct SceUsbdIsoPacketDescriptor {
    uint32_t length;
    uint32_t actual_length;
    int32_t  status;
};

struct SceUsbdTransfer;
typedef void (*SceUsbdTransferCbFn)(struct SceUsbdTransfer* transfer);

struct SceUsbdTransfer {
    SceUsbdDeviceHandle*       dev_handle;
    uint8_t                    flags;
    uint8_t                    endpoint;
    uint8_t                    type;
    uint32_t                   timeout;
    int32_t                    status;
    int32_t                    length;
    int32_t                    actual_length;
    SceUsbdTransferCbFn        callback;
    void*                      user_data;
    uint8_t*                   buffer;
    int32_t                    num_iso_packets;
    SceUsbdIsoPacketDescriptor iso_packet_desc[0];
};

struct SceUsbdTimeval {
    int64_t tv_sec;
    int64_t tv_usec;
};

#ifdef __cplusplus
static_assert(sizeof(SceUsbdDeviceDescriptor) == 18, "SceUsbdDeviceDescriptor ABI mismatch");
static_assert(offsetof(SceUsbdTransfer, dev_handle) == 0, "dev_handle offset");
static_assert(offsetof(SceUsbdTransfer, timeout) == 12, "timeout offset");
static_assert(offsetof(SceUsbdTransfer, status) == 16, "status offset");
static_assert(offsetof(SceUsbdTransfer, length) == 20, "length offset");
static_assert(offsetof(SceUsbdTransfer, actual_length) == 24, "actual_length offset");
static_assert(offsetof(SceUsbdTransfer, callback) == 32, "callback offset");
static_assert(offsetof(SceUsbdTransfer, user_data) == 40, "user_data offset");
static_assert(offsetof(SceUsbdTransfer, buffer) == 48, "buffer offset");
static_assert(offsetof(SceUsbdTransfer, num_iso_packets) == 56, "num_iso_packets offset");
static_assert(offsetof(SceUsbdTransfer, iso_packet_desc) == 60, "iso_packet_desc offset");
}
#endif

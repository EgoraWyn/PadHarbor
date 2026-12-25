#pragma once
#include "../ppu-types.h"
typedef struct { u8 bmRequestType, bRequest; u16 wValue, wIndex, wLength; } usbDeviceRequest;
typedef struct { u8 bLength, bDescriptorType, bcdUSB[2], cls[3], max, idVendor[2], idProduct[2]; } usbDeviceDescriptor;
typedef struct { u8 bLength, bDescriptorType, total[2], bNumInterfaces, bConfigurationValue; } usbConfigDescriptor;
typedef struct { u8 bLength, bDescriptorType, bInterfaceNumber, bAlternateSetting, bNumEndpoints, bInterfaceClass, bInterfaceSubClass, bInterfaceProtocol, i; } usbInterfaceDescriptor;
typedef struct { u8 bLength, bDescriptorType, bEndpointAddress, bmAttributes, wMaxPacketSize[2], bInterval; } usbEndpointDescriptor;
#define USB_DESCRIPTOR_TYPE_DEVICE 1
#define USB_DESCRIPTOR_TYPE_CONFIG 2
#define USB_DESCRIPTOR_TYPE_INTERFACE 4
#define USB_DESCRIPTOR_TYPE_ENDPOINT 5
#define USB_ENDPOINT_TRANSFER_TYPE_BITS 3
#define USB_ENDPOINT_TRANSFER_TYPE_BULK 2
#define USB_ENDPOINT_TRANSFER_TYPE_INTERRUPT 3
#define USB_ENDPOINT_DIRECTION_BITS 0x80
#define USB_ENDPOINT_DIRECTION_IN 0x80
#define USB_REQUEST_SET_CONFIGURATION 9
#define USB_REQUEST_SET_INTERFACE 11

#ifndef USB_DESCRIPTORS_H_
#define USB_DESCRIPTORS_H_

#include <stdint.h>

// HID report IDs - one physical HID interface, two logical report types
enum {
    REPORT_ID_KEYBOARD = 1,
    REPORT_ID_CONSUMER = 2,
};

#endif /* USB_DESCRIPTORS_H_ */

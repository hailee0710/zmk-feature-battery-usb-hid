/*
 * Expose battery levels of a split keyboard over a second USB HID interface.
 *
 * Report layout (HID interface 1, standard HID Battery System usages):
 *   Report ID 1: central / dongle battery, 0..100
 *   Report ID 2: peripheral slot 0 battery, 0..100
 *   Report ID 3: peripheral slot 1 battery, 0..100
 *
 * Linux's hid-input driver turns every report ID with an Absolute State of
 * Charge usage into its own power_supply (and UPower battery), named
 * hid-<uniq>-battery-<report id>. Other hosts can still read the same reports
 * through /dev/hidraw.
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>
#include <zephyr/usb/usb_device.h>
#include <zephyr/usb/class/usb_hid.h>

#include <zmk/battery.h>
#include <zmk/event_manager.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/events/usb_conn_state_changed.h>
#include <zmk/split/central.h>
#include <zmk/usb.h>
#include <zmk/workqueue.h>

LOG_MODULE_REGISTER(zmk_battery_usb_hid, CONFIG_ZMK_LOG_LEVEL);

#define BATTERY_HID_CENTRAL_REPORT_ID  0x01
#define BATTERY_HID_P0_REPORT_ID       0x02
#define BATTERY_HID_P1_REPORT_ID       0x03
#define BATTERY_HID_PART_COUNT         3

#define BATTERY_HID_REPORT_SIZE        2

static const uint8_t battery_hid_report_desc[] = {
	/*
	 * Linux's hidinput_connect() skips a HID interface that has no accepted
	 * input application collection, and Power Supply (0x84) is not in
	 * IS_INPUT_APPLICATION(). Include a field-less Generic Desktop / System
	 * Control application collection so hid-input continues and parses the
	 * Battery System fields below. It registers no input device.
	 */
	0x05, 0x01, /* Usage Page (Generic Desktop, 0x01) */
	0x09, 0x80, /* Usage (System Control, 0x80) */
	0xA1, 0x01, /* Collection (Application) */
	0xC0,       /* End Collection */

	/* Usage Page (Power Device, 0x84), Usage (Power Supply, 0x05) */
	0x06, 0x84, 0x00,
	0x09, 0x05,
	0xA1, 0x01, /* Collection (Application) */

	/* Usage Page (Battery System, 0x85) */
	0x06, 0x85, 0x00,
	0x15, 0x00, /* Logical Minimum (0) */
	0x25, 0x64, /* Logical Maximum (100) */
	0x75, 0x08, /* Report Size (8) */
	0x95, 0x01, /* Report Count (1) */

	/* Central battery */
	0x85, BATTERY_HID_CENTRAL_REPORT_ID,
	0x09, 0x65, /* Usage (Absolute State of Charge, 0x65) */
	0x81, 0x02, /* Input (Data, Variable, Absolute) */

	/* Peripheral slot 0 */
	0x85, BATTERY_HID_P0_REPORT_ID,
	0x09, 0x65,
	0x81, 0x02,

	/* Peripheral slot 1 */
	0x85, BATTERY_HID_P1_REPORT_ID,
	0x09, 0x65,
	0x81, 0x02,

	0xC0, /* End Collection */
};

static const struct device *hid_dev;
static K_SEM_DEFINE(report_sem, 1, 1);

/* Geometrically stable buffers for GET_REPORT and input reports. */
static uint8_t get_report_buf[BATTERY_HID_PART_COUNT][BATTERY_HID_REPORT_SIZE];
static uint8_t in_report_buf[BATTERY_HID_PART_COUNT][BATTERY_HID_REPORT_SIZE];

static atomic_t pending_parts;

static void report_work_handler(struct k_work *work);
K_WORK_DEFINE(report_work, report_work_handler);

static uint8_t clamp_percent(uint8_t level) {
	return level > 100 ? 100 : level;
}

static uint8_t battery_level_for_part(uint8_t part) {
	if (part == 0) {
		return clamp_percent(zmk_battery_state_of_charge());
	}

#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
	const uint8_t peripheral = part - 1;
	if (peripheral < CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS) {
		uint8_t level = 0;
		if (zmk_split_central_get_peripheral_battery_level(peripheral, &level) == 0) {
			return clamp_percent(level);
		}
	}
#endif
	return 0;
}

static int get_report_cb(const struct device *dev, struct usb_setup_packet *setup, int32_t *len,
			 uint8_t **data) {
	ARG_UNUSED(dev);

	const uint8_t report_type = setup->wValue >> 8;
	const uint8_t report_id = setup->wValue & 0xff;

	if (report_type != 0x01) { /* HID input report */
		return -ENOTSUP;
	}
	if (report_id < BATTERY_HID_CENTRAL_REPORT_ID || report_id > BATTERY_HID_P1_REPORT_ID) {
		return -EINVAL;
	}

	const uint8_t part = report_id - BATTERY_HID_CENTRAL_REPORT_ID;
	get_report_buf[part][0] = report_id;
	get_report_buf[part][1] = battery_level_for_part(part);

	*data = get_report_buf[part];
	*len = BATTERY_HID_REPORT_SIZE;
	return 0;
}

static void int_in_ready_cb(const struct device *dev) {
	ARG_UNUSED(dev);
	k_sem_give(&report_sem);
}

static const struct hid_ops battery_hid_ops = {
	.get_report = get_report_cb,
	.int_in_ready = int_in_ready_cb,
};

static void send_part_report(uint8_t part) {
	if (!hid_dev) {
		return;
	}

	in_report_buf[part][0] = BATTERY_HID_CENTRAL_REPORT_ID + part;
	in_report_buf[part][1] = battery_level_for_part(part);

	if (k_sem_take(&report_sem, K_MSEC(100)) != 0) {
		LOG_WRN("HID battery report semaphore busy (part %u)", part);
		return;
	}

	int err = hid_int_ep_write(hid_dev, in_report_buf[part], BATTERY_HID_REPORT_SIZE, NULL);
	if (err) {
		k_sem_give(&report_sem);
		if (err != -EAGAIN) {
			LOG_DBG("HID battery report part %u failed: %d", part, err);
		}
	}
}

static void report_work_handler(struct k_work *work) {
	ARG_UNUSED(work);

	atomic_val_t parts = atomic_set(&pending_parts, 0);
	for (uint8_t part = 0; part < BATTERY_HID_PART_COUNT; part++) {
		if (parts & BIT(part)) {
			send_part_report(part);
		}
	}
}

static void queue_part_report(uint8_t part) {
	if (part >= BATTERY_HID_PART_COUNT) {
		return;
	}
	atomic_or(&pending_parts, BIT(part));
	k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &report_work);
}

static void queue_all_reports(void) {
	atomic_or(&pending_parts, BIT_MASK(BATTERY_HID_PART_COUNT));
	k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &report_work);
}

static int central_battery_listener(const zmk_event_t *eh) {
	const struct zmk_battery_state_changed *ev = as_zmk_battery_state_changed(eh);
	if (ev == NULL) {
		return ZMK_EV_EVENT_BUBBLE;
	}
	queue_part_report(0);
	return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(battery_usb_hid_central, central_battery_listener);
ZMK_SUBSCRIPTION(battery_usb_hid_central, zmk_battery_state_changed);

#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
static int peripheral_battery_listener(const zmk_event_t *eh) {
	const struct zmk_peripheral_battery_state_changed *ev =
		as_zmk_peripheral_battery_state_changed(eh);
	if (ev == NULL) {
		return ZMK_EV_EVENT_BUBBLE;
	}
	if (ev->source < CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS) {
		queue_part_report(ev->source + 1);
	}
	return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(battery_usb_hid_peripheral, peripheral_battery_listener);
ZMK_SUBSCRIPTION(battery_usb_hid_peripheral, zmk_peripheral_battery_state_changed);
#endif /* CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING */

static int usb_state_listener(const zmk_event_t *eh) {
	const struct zmk_usb_conn_state_changed *ev = as_zmk_usb_conn_state_changed(eh);
	if (ev != NULL && ev->conn_state == ZMK_USB_CONN_HID) {
		queue_all_reports();
	}
	return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(battery_usb_hid_usb, usb_state_listener);
ZMK_SUBSCRIPTION(battery_usb_hid_usb, zmk_usb_conn_state_changed);

static int battery_usb_hid_init(void) {
	hid_dev = device_get_binding("HID_1");
	if (!hid_dev) {
		LOG_ERR("HID_1 not found; set CONFIG_USB_HID_DEVICE_COUNT=2");
		return -ENODEV;
	}

	usb_hid_register_device(hid_dev, battery_hid_report_desc,
				sizeof(battery_hid_report_desc), &battery_hid_ops);
	int err = usb_hid_init(hid_dev);
	if (err) {
		LOG_ERR("usb_hid_init(HID_1) failed: %d", err);
		return err;
	}

	LOG_INF("Battery USB HID interface ready (HID_1)");
	return 0;
}

SYS_INIT(battery_usb_hid_init, APPLICATION, 91);

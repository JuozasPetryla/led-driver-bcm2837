/* 
 * led_my_led.c - Using GPIO to control the LED on/off
 */

#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/types.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <linux/gpio/machine.h>
#include <linux/gpio/consumer.h>
#include <linux/workqueue.h>
#include <linux/mutex.h>
#include <linux/jiffies.h>
#include <linux/string.h>

#include <asm/errno.h>

#define DEVICE_NAME "my_led"
#define DEVICE_CNT 1
#define BUF_LEN 4

static char control_signal[BUF_LEN];
static unsigned long device_buffer_size = 0;
static struct gpiod_lookup_table led_gpio_table = {
	.dev_id = NULL,
	.table = {
		GPIO_LOOKUP("pinctrl-bcm2835", 27, "my_led", GPIO_ACTIVE_HIGH),
		{ }
	}
};

struct LED_dev {
	dev_t dev_num;
	int major_num, minor_num;
	struct cdev cdev;
	struct class *cls;
	struct device *dev;
};

static struct LED_dev led_device;
static struct gpio_desc *led_gpio;
static DEFINE_MUTEX(led_lock);
static struct delayed_work blink_work;

static int device_open(struct inode *inode, struct file *file)
{
	return 0;
}

static int device_release(struct inode *inode, struct file *file)
{
	return 0;
}

static ssize_t device_write(struct file *file, const char __user *buffer, size_t length, loff_t *offset)
{
	device_buffer_size = min_t(size_t, BUF_LEN, length);
	
	if (copy_from_user(control_signal, buffer, device_buffer_size)) {
		return -EFAULT;
	}

	switch (control_signal[0]) {
		case '0':
			pr_alert("LED_OFF\n");
			gpiod_set_value(led_gpio, 0);
			break;
		case '1':
			pr_alert("LED_ON\n");
			gpiod_set_value(led_gpio, 1);
			break;
		default:
			pr_warn("Invalid value!\n");
			break;
	}

	*offset += device_buffer_size;

	return device_buffer_size;
}

static struct file_operations fops = {
	.owner = THIS_MODULE,
	.write = device_write,
	.open = device_open,
	.release = device_release,
};

static int __init led_init(void)
{
	int ret = 0;

	if (led_device.major_num) {
		led_device.dev_num = MKDEV(led_device.major_num, led_device.minor_num);
		ret = register_chrdev_region(led_device.dev_num, DEVICE_CNT, DEVICE_NAME);
	} else {
		ret = alloc_chrdev_region(&led_device.dev_num, 0, DEVICE_CNT, DEVICE_NAME);
	}

	if (ret < 0) {
		pr_alert("Failed to register character device, error: %d\n", ret);
		return ret;
	}

	pr_info("Major = %d, Minor = %d\n", MAJOR(led_device.dev_num), MINOR(led_device.dev_num));

	led_device.cdev.owner = THIS_MODULE;
	cdev_init(&led_device.cdev, &fops);

	ret = cdev_add(&led_device.cdev, led_device.dev_num, 1);
	if (ret) {
		pr_err("Failed to add the device to the system\n");
		goto fail1;
	}

	led_device.cls = class_create(DEVICE_NAME);
	if (IS_ERR(led_device.cls)) {
		pr_err("Failed to create class for device\n");
		ret = PTR_ERR(led_device.cls);
		goto fail2;
	}

	led_device.dev = device_create(led_device.cls, NULL, led_device.dev_num, NULL, DEVICE_NAME);
	if (IS_ERR(led_device.dev)) {
		pr_err("Failed to create the device file\n");
		ret = PTR_ERR(led_device.dev);
		goto fail3;
	}

	pr_info("Device created on /dev/%s\n", DEVICE_NAME);

	gpiod_add_lookup_table(&led_gpio_table);
	led_gpio = gpiod_get(NULL, DEVICE_NAME, GPIOD_OUT_LOW);
	if (IS_ERR(led_gpio)) {
		ret = PTR_ERR(led_gpio);
		pr_err("Unable to request GPIOs for LEDs: %d\n", ret);
		goto fail4;
	}

	return 0;

fail4:
	device_destroy(led_device.cls, led_device.dev_num);
	gpiod_remove_lookup_table(&led_gpio_table);
fail3:
	class_destroy(led_device.cls);
fail2:
	cdev_del(&led_device.cdev);
fail1:
	unregister_chrdev_region(led_device.dev_num, DEVICE_CNT);

	return ret;
}

static void __exit led_exit(void)
{
	if (!IS_ERR_OR_NULL(led_gpio)) {
		gpiod_set_value(led_gpio, 0);
		gpiod_put(led_gpio);
		gpiod_remove_lookup_table(&led_gpio_table);
	}

	device_destroy(led_device.cls, led_device.dev_num);
	class_destroy(led_device.cls);
	cdev_del(&led_device.cdev);
	unregister_chrdev_region(led_device.dev_num, DEVICE_CNT);
}

module_init(led_init);
module_exit(led_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Simple example led legacy driver");


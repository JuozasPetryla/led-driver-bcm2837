/* 
 * led_my_led.c - Using GPIO to control the LED on/off
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/mod_devicetable.h>
#include <linux/gpio/consumer.h>
#include <linux/leds.h>
#include <linux/workqueue.h>
#include <linux/mutex.h>

#include <asm/errno.h>

#define DEVICE_NAME "my_led"

#define DEFAULT_BLINK_PERIOD_S 0
#define MAX_BLINK_PERIOD_S 100

struct led_device_data {
	struct gpio_desc *gpio;
	struct led_classdev cdev;

	struct delayed_work blink_work;
	struct mutex lock;

	bool led_state;
	bool blinking;
	unsigned int blink_period_s;
};

static void my_led_set(struct led_classdev *cdev, enum led_brightness brightness)
{
	struct led_device_data *data = container_of(cdev, struct led_device_data, cdev);

	cancel_delayed_work_sync(&data->blink_work);

	mutex_lock(&data->lock);
	data->blinking = false;
	data->led_state = brightness ? true : false;
	gpiod_set_value_cansleep(data->gpio, data->led_state);
	mutex_unlock(&data->lock);
}

static void blink_worker(struct work_struct *work)
{
	struct delayed_work *dwork = to_delayed_work(work);
	struct led_device_data *data = container_of(dwork, struct led_device_data, blink_work);

	mutex_lock(&data->lock);

	if (data->blinking) {
		data->led_state = !data->led_state;
		gpiod_set_value_cansleep(data->gpio, data->led_state);

		schedule_delayed_work(&data->blink_work, secs_to_jiffies(data->blink_period_s));
	}

	mutex_unlock(&data->lock);
}

static ssize_t blink_control_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_device_data *data = container_of(cdev, struct led_device_data, cdev);

	char cmd;
	unsigned int period;
	int parsed;

	parsed = sscanf(buf, "%c %u", &cmd, &period);
	if (parsed < 1)
		return -EINVAL;

	switch (cmd) {
		case '0':
			cancel_delayed_work_sync(&data->blink_work);
			
			mutex_lock(&data->lock);
			data->blinking = false;
			data->led_state = false;
			gpiod_set_value_cansleep(data->gpio, 0);
			mutex_unlock(&data->lock);
			break;
		case '1':
			cancel_delayed_work_sync(&data->blink_work);
			
			mutex_lock(&data->lock);
			data->blinking = false;
			data->led_state = true;
			gpiod_set_value_cansleep(data->gpio, 1);
			mutex_unlock(&data->lock);
			break;
		case '2':
			cancel_delayed_work_sync(&data->blink_work);
			
			mutex_lock(&data->lock);

			if (parsed == 2) {
				if (period > MAX_BLINK_PERIOD_S) {
					mutex_unlock(&data->lock);
					pr_warn("Invalid blink period: %u s\n", period);
					return -EINVAL;
				}
				data->blink_period_s = period;
			}
			data->blinking = true;
			data->led_state = true;
			gpiod_set_value_cansleep(data->gpio, 1);

			mutex_unlock(&data->lock);

			schedule_delayed_work(&data->blink_work, secs_to_jiffies(data->blink_period_s));
			break;
		default:
			pr_warn("Invalid value!\n");
			return -EINVAL;
	}

	return count;
}
static DEVICE_ATTR_WO(blink_control);

static int device_probe(struct platform_device *pdev)
{
	pr_info("Probing for device\n");
	struct led_device_data *data;
	int ret;

	data = devm_kzalloc(&pdev->dev, sizeof(*data), GFP_KERNEL);
	if (!data) {
		pr_err("Failed to allocate data for device\n");
		return -ENOMEM;
	}

	data->gpio = devm_gpiod_get(&pdev->dev, NULL, GPIOD_OUT_LOW);
	if (IS_ERR(data->gpio)) {
		return dev_err_probe(&pdev->dev, PTR_ERR(data->gpio), "Failed to get GPIO\n");
	}

	mutex_init(&data->lock);
	INIT_DELAYED_WORK(&data->blink_work, blink_worker);

	data->blinking = false;

	const char *state;
	data->led_state = false;
	if (!of_property_read_string(pdev->dev.of_node, "default-state", &state)) {
		if (!strcmp(state, "on")) {
			data->led_state = true;
			gpiod_set_value_cansleep(data->gpio, data->led_state);
		}
	}

	of_property_read_u32(pdev->dev.of_node, "blink-period", &data->blink_period_s);

	const char *label;
	if (!of_property_read_string(pdev->dev.of_node, "label", &label)) {
		data->cdev.name = label;
		pr_info("Device label set from dt (%s)\n", label);
	} else {
		data->cdev.name = DEVICE_NAME;
		pr_info("Device label set to default (%s)\n", DEVICE_NAME);
	}

	data->cdev.max_brightness = 1;
	data->cdev.brightness_set = my_led_set;

	platform_set_drvdata(pdev, data);

	ret = devm_led_classdev_register(&pdev->dev, &data->cdev);
	if (ret) {
		pr_err("Failed to register character device (%s)\n", data->cdev.name);
		return ret;
	}

	ret = device_create_file(data->cdev.dev, &dev_attr_blink_control);
	if (ret) {
		pr_err("Failed to create custom blink control file for device (%s)\n", data->cdev.name);
		return ret;
	}

	return 0;
}

static void device_remove(struct platform_device *pdev)
{
	struct led_device_data *data = platform_get_drvdata(pdev);

	device_remove_file(data->cdev.dev, &dev_attr_blink_control);
	cancel_delayed_work_sync(&data->blink_work);
	gpiod_set_value_cansleep(data->gpio, 0);
}

static const struct of_device_id led_of_match[] = {
	{ .compatible = "myvendor,my-led" },
	{ }
};

static struct platform_driver led_driver = {
	.probe = device_probe,
	.remove = device_remove,
	.driver = {
		.name = DEVICE_NAME,
		.of_match_table = led_of_match
	}
};

static int __init led_init(void)
{
	int ret = 0;

	ret = platform_driver_register(&led_driver);
	if (ret) {
		pr_err("Unable to register driver: error %d\n", ret);
		return ret;
	}
	pr_info("Led platform (%s) driver registered\n", DEVICE_NAME);

	return 0;
}

static void __exit led_exit(void)
{
	platform_driver_unregister(&led_driver);
}

module_init(led_init);
module_exit(led_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Simple example led legacy driver");


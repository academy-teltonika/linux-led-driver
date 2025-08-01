#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/gpio/consumer.h>
#include <linux/cdev.h>
#include <linux/fs.h>

#define MAX_BUF_LEN 128

static const size_t g_max_devices = 3;
static size_t g_current_devices = 0;

static struct class *g_device_class;
static dev_t g_device_major;

// TODO Need a mutex here?
struct device_data {
  struct gpio_desc *led_gpio;
  dev_t device_number;
  struct cdev cdev;

  bool led_state;
  size_t led_interval;
};

static struct device *get_driver_device_from_file(struct file *file) {
  struct kobject *driver_device_kobj = file->f_inode->i_cdev->kobj.parent;
  return container_of(driver_device_kobj, struct device, kobj);
}

static void change_led_state(struct device_data *data, bool state, size_t interval) {
  return;
}

static ssize_t read(struct file *file, char __user *user_buf, size_t count, loff_t *offset ) {
  if (*offset > 0) {
    return 0;
  }

  struct device *dev = get_driver_device_from_file(file);
  struct device_data *data = dev_get_drvdata(dev); // Will this blow up in certain conditions? Idk.

  char buf[MAX_BUF_LEN];
  snprintf(buf,
    sizeof(buf),
    "STATE %s\nINTERVAL %d\n",
    data->led_state ? "on" : "off",
    data->led_interval
  );
  size_t data_len = strlen(buf);

  if (count > data_len) {
    count = data_len;
  }

  if (copy_to_user(user_buf, buf, count)) {
    return -EFAULT;
  }

  *offset += count;

  return count;
}

static ssize_t write(struct file *file, const char __user *user_buf, size_t count, loff_t *offset) {

  char buf[MAX_BUF_LEN];
  size_t num_to_copy = sizeof(buf);
  size_t num_copied;

  if (count < num_to_copy) {
    num_to_copy = count;
  }

  num_copied = copy_from_user(buf, user_buf, num_to_copy);
  printk("NUM_TO_COPY=%d", )
  printk("NUM_COPIED=%d", num_copied);
  printk("NUM_COPIED=%d", num_copied);
  
  return count;
}

static struct file_operations cdev_operations = {
  .owner = THIS_MODULE,
  .read = read,
  .write = write,
};

static int driver_probe(struct platform_device *pdev) {
  int result;
  struct device *dev = &pdev->dev;

  dev_info(dev, "Probing");

  if (g_current_devices == g_max_devices) {
    dev_err(dev, "Driver only supports up to %d devices", g_max_devices);
    return -1; // TODO Correct error number.
  }

  struct device_data *data = devm_kzalloc(dev, sizeof(struct device_data), GFP_KERNEL);
	if (!data) {
		result = -ENOMEM;
	}

  data->led_gpio= devm_gpiod_get(dev, "power", GPIOD_OUT_HIGH); // Managed.
  if (IS_ERR(data->led_gpio)) {
    dev_err(dev, "Failed to bind led GPIO.");
    // TODO kzalloc memory leak.
    return -1; // TODO Correct error number.
  }

  cdev_init(&data->cdev, &cdev_operations);
  cdev_set_parent(&data->cdev, &dev->kobj);
  data->device_number = MKDEV(g_device_major, g_current_devices);
  result = cdev_add(&data->cdev, data->device_number, 1);
  if (result) {
    dev_err(&pdev->dev, "Failed to create character device.");
    // TODO kzalloc memory leak.
    return result;
  }

  struct device* device = device_create(
    g_device_class,
    dev,
    data->device_number,
    NULL,
    "led%u",
    g_current_devices
  );
  if (IS_ERR(device)) {
    dev_err(dev, "Failed to create sysfs device");
    // TODO kzalloc memory leak.
    return -2; // TODO Correct error number.
  }

  dev_set_drvdata(dev, data);

  g_current_devices++;
  return 0;
}

static void driver_remove(struct platform_device *pdev) {
  struct device *dev = &pdev->dev;
  dev_info(dev, "Removing...");

  struct device_data *data = dev_get_drvdata(dev);

  device_destroy(g_device_class, data->device_number);
  dev_info(dev, "Removed device from sysfs");

  cdev_del(&data->cdev);
  dev_info(dev, "Unregistered cdev");

  // TODO Currently does not release device minor number.
}

static const struct of_device_id driver_match[] = {
  { .compatible = "led-device" },
  {},
};

static struct platform_driver led_driver = {
  .driver = {
    .name = "led-driver",
    .owner = THIS_MODULE,
    .of_match_table = driver_match,
  },
  .probe = driver_probe,
  .remove = driver_remove,
};

int init_module() {
  int result;
  
  g_device_class = class_create("led");
  if (IS_ERR(g_device_class)) {
    return -1; // TODO Correct error number.
  }

  dev_t device_number;
  result = alloc_chrdev_region(&device_number, 0, g_max_devices, "led-driver");
  if (result) {
    return result;
  }
  g_device_major = MAJOR(device_number); // TODO Is MAJOR macro needed?

  result = platform_driver_register(&led_driver);
  if (result) {
    return result;
  }

  return 0;
}

void cleanup_module() {
  platform_driver_unregister(&led_driver);
  class_destroy(g_device_class);
  unregister_chrdev_region(g_device_major, 1);
}

MODULE_LICENSE("GPL");

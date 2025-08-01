#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/gpio/consumer.h>
#include <linux/cdev.h>
#include <linux/fs.h>

static struct {
  struct gpio_desc *led_gpio;
  dev_t cdev_number;
  struct cdev cdev;
  bool led_state;
} driver_data;

static ssize_t read(struct file *file, char __user *buffer, size_t count, loff_t *ppos ) {
  return 0;
}

static ssize_t write(struct file *file, const char __user *buffer, size_t count, loff_t *ppos) {
  return 0;
}

static struct file_operations cdev_operations = {
  .owner = THIS_MODULE,
  .read = read,
  .write = write,
};

static int driver_probe(struct platform_device *pdev) {
  int result;

  dev_info(&pdev->dev, "Probing");

  driver_data.led_gpio= devm_gpiod_get(&pdev->dev, "power", GPIOD_OUT_HIGH);
  if (IS_ERR(driver_data.led_gpio)) {
    dev_err(&pdev->dev, "Failed to bind led GPIO.");
    return -1; // TODO Correct error number.
  }

  result = alloc_chrdev_region(&driver_data.cdev_number, 0, 1, "led-driver");
  if (result) {
    dev_err(&pdev->dev, "Failed to register device number: %i.", result); // TODO: Error string.
    return result;
  }
  dev_info(&pdev->dev, "Cdev_number = %i", result);

  cdev_init(&driver_data.cdev, &cdev_operations);
  result = cdev_add(&driver_data.cdev, driver_data.cdev_number, 1);
  if (result) {
    dev_err(&pdev->dev, "Failed to create character device: %i.", result); // TODO: Error string.
    unregister_chrdev_region(driver_data.cdev_number, 1);
    return result;
  }

  return 0;
}

static void driver_remove(struct platform_device *pdev) {
  dev_info(&pdev->dev, "Removing");
  cdev_del(&driver_data.cdev);
  unregister_chrdev_region(driver_data.cdev_number, 1);
  dev_info(&pdev->dev, "Unregistered cdev number");
  dev_info(&pdev->dev, "Data is NULL.");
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
  platform_driver_register(&led_driver);
  return 0;
}

void cleanup_module() {
  platform_driver_unregister(&led_driver);
}

MODULE_LICENSE("GPL");

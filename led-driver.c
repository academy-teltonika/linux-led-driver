#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/gpio/consumer.h>
#include <linux/cdev.h>
#include <linux/fs.h>
#include <linux/delay.h>
#include <linux/string.h>

#define MAX_BUF_LEN 128

// TODO: Dynamically allocate minor numbers without a limit (if possible).
#define MAX_DEVICES 3
static size_t g_current_devices = 0;
static bool g_device_minor_allocation_list[MAX_DEVICES] = {};

static dev_t g_device_major;
static struct class *g_device_class;

struct led_state {
  bool power;
  uint32_t blink_interval;
  uint32_t blink_length;
};

struct device_data {
  dev_t device_number;
  struct cdev cdev;
  struct gpio_desc *led_gpio;
  struct timer_list led_blink_timer;
  bool led_blink_timer_previous_state;
  struct led_state led_state;
};

static bool get_device_minor(dev_t *num) {
  for (int i = 0; i < MAX_DEVICES; i++) {
    if (!g_device_minor_allocation_list[i]) {
      g_device_minor_allocation_list[i] = true;
      g_current_devices++;
      *num = MKDEV(g_device_major, i);
      return true;
    }
  }
  return false;
}

static void free_device_minor(dev_t num) {
  g_device_minor_allocation_list[MINOR(num)] = false;
  g_current_devices--;
}

static struct device *get_driver_device_from_file(struct file *file) {
  struct kobject *driver_device_kobj = file->f_inode->i_cdev->kobj.parent;
  return container_of(driver_device_kobj, struct device, kobj);
}

static bool parse_input(char *input, size_t len, struct led_state *state) {
  const char *DELIMITERS = " \n";
  char *power_str = strsep(&input, DELIMITERS);
  char *blink_interval_str = strsep(&input, DELIMITERS);
  char *blink_length_str = strsep(&input, DELIMITERS);

  if (strncmp(power_str, "on", len) == 0) {
    state->power = true;
  } else if (strncmp(power_str, "off", len) == 0) {
    state->power = false;
  } else {
    return false;
  }

  // Safe, as we are only parsing integers.
  if (sscanf(blink_interval_str, "%d", &state->blink_interval) != 1) {
    return false;
  }

  if (sscanf(blink_length_str, "%d", &state->blink_length) != 1) {
    return false;
  }

  return true;
}

static void blink_led(struct timer_list *timer) {
  struct device_data *data = container_of(timer, struct device_data, led_blink_timer);
  struct led_state *led_state = &data->led_state; 
  bool *blink_previous_state = &data->led_blink_timer_previous_state;

  if (*blink_previous_state) {
    gpiod_direction_output(data->led_gpio, false);
    *blink_previous_state = false;
    mod_timer(timer, jiffies + msecs_to_jiffies(led_state->blink_interval));
  } else {
    gpiod_direction_output(data->led_gpio, true);
    *blink_previous_state = true;
    mod_timer(timer, jiffies + msecs_to_jiffies(led_state->blink_length));
  }
}

static void update_led_state(struct device_data *data, struct led_state state) {
  timer_shutdown_sync(&data->led_blink_timer);

  data->led_state = state;

  if (state.power && state.blink_interval > 0 && state.blink_length > 0) {
    data->led_blink_timer_previous_state = false;
    timer_setup(&data->led_blink_timer, blink_led, 0);
    blink_led(&data->led_blink_timer);
  } else {
    gpiod_direction_output(data->led_gpio, state.power);
  }
}

static ssize_t read(struct file *file, char __user *user_buf,
                    size_t count, loff_t *offset ) {
  if (*offset > 0) {
    return 0;
  }

  struct device *dev = get_driver_device_from_file(file);
  struct device_data *data = dev_get_drvdata(dev);

  char buf[MAX_BUF_LEN];
  snprintf(buf,
    sizeof(buf),
    "STATE %s\nBLINK\n├── INTERVAL %d\n└── LENGTH %d\n",
    data->led_state.power ? "on" : "off",
    data->led_state.blink_interval,
    data->led_state.blink_length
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

static ssize_t write(struct file *file, const char __user *user_buf,
                     size_t count, loff_t *offset) {
  char buf[MAX_BUF_LEN] = {};
  if (count >= sizeof(buf)) {
    count = sizeof(buf) - 1;    
  }

  if (copy_from_user(buf, user_buf, count)) {
    return -EFAULT;
  }

  struct led_state state;
  if (!parse_input(buf, sizeof(buf), &state)) {
    goto end;
  }
  
  struct device *dev = get_driver_device_from_file(file);
  struct device_data *data = dev_get_drvdata(dev); 
  update_led_state(data, state);
  
end:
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

  if (g_current_devices == MAX_DEVICES) {
    dev_err(dev, "Driver only supports up to %d devices", MAX_DEVICES);
    return -ENOSPC; // Might be a better error for this.
  }

  struct device_data *data = devm_kzalloc(dev, sizeof(struct device_data),
                                          GFP_KERNEL);
	if (!data) {
		return -ENOMEM;
	}

	enum gpiod_flags gpio_flags = GPIOD_OUT_LOW;
  data->led_gpio= devm_gpiod_get(dev, "power", gpio_flags);
  if (IS_ERR(data->led_gpio)) {
    dev_err(dev, "Failed to bind led GPIO.");
    return PTR_ERR(data->led_gpio);
  }
  data->led_state.power = gpio_flags == GPIOD_OUT_HIGH;

  cdev_init(&data->cdev, &cdev_operations);
  cdev_set_parent(&data->cdev, &dev->kobj);
  // Should always succeed as device limit is checked at the start of probing.
  BUG_ON(!get_device_minor(&data->device_number));
  result = cdev_add(&data->cdev, data->device_number, 1);
  if (result) {
    dev_err(&pdev->dev, "Failed to create character device.");
    goto cdev_error;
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
    result = PTR_ERR(device);
    goto device_error;
  }

  dev_set_drvdata(dev, data);

  return 0;

  device_error:
  device_destroy(g_device_class, data->device_number);
  cdev_error:
  cdev_del(&data->cdev);
  free_device_minor(data->device_number);

  return result;
}

static void driver_remove(struct platform_device *pdev) {
  struct device *dev = &pdev->dev;
  struct device_data *data = dev_get_drvdata(dev);

  timer_shutdown_sync(&data->led_blink_timer);
  device_destroy(g_device_class, data->device_number);
  cdev_del(&data->cdev);
  free_device_minor(data->device_number);

  dev_info(dev, "Removed");
}

static const struct of_device_id g_driver_match[] = {
  { .compatible = "led-device" },
  {},
};

static struct platform_driver g_led_driver = {
  .driver = {
    .name = "led-driver",
    .owner = THIS_MODULE,
    .of_match_table = g_driver_match,
  },
  .probe = driver_probe,
  .remove = driver_remove,
};

int init_module() {
  int result;
  
  g_device_class = class_create("led");
  if (IS_ERR(g_device_class)) {
    printk(KERN_ERR "Failed to create sysfs class");
    return PTR_ERR(g_device_class);
  }

  result = alloc_chrdev_region(&g_device_major, 0, MAX_DEVICES, "led-driver");
  if (result) {
    goto device_alloc_error;
  }
  g_device_major = MAJOR(g_device_major);

  result = platform_driver_register(&g_led_driver);
  if (result) {
    goto driver_register_error;
  }

  return 0;

  driver_register_error:
  unregister_chrdev_region(g_device_major, MAX_DEVICES);
  device_alloc_error:
  class_destroy(g_device_class);

  return result;
}

void cleanup_module() {
  platform_driver_unregister(&g_led_driver);
  class_destroy(g_device_class);
  unregister_chrdev_region(g_device_major, MAX_DEVICES);
}

MODULE_LICENSE("GPL");

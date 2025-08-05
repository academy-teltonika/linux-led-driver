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

static const size_t g_max_devices = 3;
static size_t g_current_devices = 0;

static struct class *g_device_class;
static dev_t g_device_major;
static struct workqueue_struct *g_workqueue; 

struct led_state {
  bool power;
  size_t blink_interval;
  size_t blink_length;
};

struct device_data {
  // struct mutex lock;
  dev_t device_number;
  struct cdev cdev;
  struct gpio_desc *led_gpio;
  bool led_blink_enabled; // Hacky.
  struct work_struct led_blink_work;
  struct led_state led_state;
};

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

static void blink_led(struct work_struct *work) {
  struct device_data *data = container_of(work, struct device_data, led_blink_work);
  while(true) {
    gpiod_direction_output(data->led_gpio, true);
    msleep(data->led_state.blink_length);
    gpiod_direction_output(data->led_gpio, false);
    msleep(data->led_state.blink_interval);
  }
}

static void update_led_state(struct device_data *data, struct led_state state) {
  // mutex_lock(data->mutex);
  data->led_state = state;

  cancel_work(&data->led_blink_work);
    
  if (state.power && state.blink_interval > 0 && state.blink_length > 0) {
    // INIT_WORK(&data->led_blink_work, blink_led);
    // queue_work(g_workqueue, &data->led_blink_work);
  } else {
    gpiod_direction_output(data->led_gpio, data->led_state.power);
  }

  // mutex_unlock(data->mutex);
}

static ssize_t read(struct file *file, char __user *user_buf,
                    size_t count, loff_t *offset ) {
  if (*offset > 0) {
    return 0;
  }
  printk("READING");

  // Will this blow up in certain conditions? Idk.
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
  
  // Will this blow up in certain conditions? Idk.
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

  if (g_current_devices == g_max_devices) {
    dev_err(dev, "Driver only supports up to %d devices", g_max_devices);
    return -1; // TODO Correct error number.
  }

  struct device_data *data = devm_kzalloc(dev, sizeof(struct device_data), GFP_KERNEL);
	if (!data) {
		result = -ENOMEM;
	}

	enum gpiod_flags gpio_flags = GPIOD_OUT_LOW;
  data->led_gpio= devm_gpiod_get(dev, "power", gpio_flags);
  if (IS_ERR(data->led_gpio)) {
    dev_err(dev, "Failed to bind led GPIO.");
    // TODO kzalloc memory leak.
    return -1; // TODO Correct error number.
  }
  data->led_state.power = gpio_flags == GPIOD_OUT_HIGH;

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
  struct device_data *data = dev_get_drvdata(dev);

  device_destroy(g_device_class, data->device_number);
  cdev_del(&data->cdev);

  dev_info(dev, "Removed");
  // Currently does not release internal dev minor number upon device removal.
  // Probably does not need to, as there is not intention of supporting
  // hot-plugging in this driver.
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
  printk("INIT");
  int result;
  
  g_device_class = class_create("led");
  if (IS_ERR(g_device_class)) {
    return -1; // TODO Correct error number.
  }

  result = alloc_chrdev_region(&g_device_major, 0, g_max_devices, "led-driver");
  if (result) {
    // TODO Free chrdev_region, remove class.
    return result;
  }
  g_device_major = MAJOR(g_device_major);

  g_workqueue = alloc_workqueue("led-driver-wq", WQ_HIGHPRI, g_max_devices);
  if (g_workqueue == NULL) {
    return -2; // TODO Correct error number.
  }

  result = platform_driver_register(&g_led_driver);
  if (result) {
    return result;
  }

  return 0;
}

void cleanup_module() {
  printk("CLEANUP");
  flush_workqueue(g_workqueue);
  platform_driver_unregister(&g_led_driver);
  class_destroy(g_device_class);
  unregister_chrdev_region(g_device_major, 1);
}

MODULE_LICENSE("GPL");

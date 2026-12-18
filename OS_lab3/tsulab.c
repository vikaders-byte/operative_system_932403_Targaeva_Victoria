#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <linux/ktime.h>

static struct proc_dir_entry *proc_file;

// Функция чтения из /proc/tsulab
static ssize_t procfile_read(struct file *file, char __user *buffer, 
                             size_t buffer_length, loff_t *offset) 
{
    char message[64];
    size_t length;
    time64_t current_time;

    if (*offset != 0)
        return 0;

    current_time = ktime_get_real_seconds();
    length = snprintf(message, sizeof(message),
                      "Current time: %lld seconds since 1970-01-01\n",
                      (long long)current_time);

    if (length > buffer_length)
        length = buffer_length;

    if (copy_to_user(buffer, message, length))
        return -EFAULT;

    *offset += length;
    return length;
}

// Структура операций для proc файла
// Проверка версии
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 6, 0)
static const struct proc_ops proc_file_ops = {
    .proc_read = procfile_read,
};
#else
static const struct file_operations proc_file_ops = {
    .read = procfile_read,
};
#endif

// Инициализация (insmod)
static int __init tsulab_init(void) 
{
    // 1. Вывод (dmesg)
    pr_info("Welcome to the Tomsk State University\n");

    // 2. Создание файла в /proc
    proc_file = proc_create("tsulab", 0644, NULL, &proc_file_ops);
    
    if (!proc_file) {
        pr_err("Failed to create /proc/tsulab\n");
        return -ENOMEM;
    }

    return 0; // Успех
}

// Функция завершения (rmmod)
static void __exit tsulab_exit(void) 
{
    proc_remove(proc_file);
    pr_info("Tomsk State University forever!\n");
}

module_init(tsulab_init);
module_exit(tsulab_exit);

MODULE_LICENSE("GPL");

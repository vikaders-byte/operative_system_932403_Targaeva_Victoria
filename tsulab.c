#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/version.h> // Нужно для проверки версии ядра

// Глобальная переменная для хранения указателя на файл в proc
static struct proc_dir_entry *proc_file;

// Функция чтения из /proc/tsulab
static ssize_t procfile_read(struct file *file, char __user *buffer, 
                             size_t buffer_length, loff_t *offset) 
{
    char message[] = "System is running smoothly! (Tomsk State University)\n"; 
    size_t length;

    if (*offset != 0)
        return 0;
    length = min(strlen(message), buffer_length);
    if (copy_to_user(buffer, message, length))
        return -EFAULT;
    *offset = length;
    return length;
}

// Структура операций для proc файла
// Используем проверку версии ядра как на Слайде 14
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 6, 0)
static const struct proc_ops proc_file_ops = {
    .proc_read = procfile_read,
};
#else
static const struct file_operations proc_file_ops = {
    .read = procfile_read,
};
#endif

// Функция инициализации (вызывается при insmod)
static int __init tsulab_init(void) 
{
    // 1. Вывод в лог ядра (dmesg)
    pr_info("Welcome to the Tomsk State University\n");

    // 2. Создание файла в /proc
    // Аргументы: имя, права доступа, родитель (NULL = корень /proc), операции
    proc_file = proc_create("tsulab", 0644, NULL, &proc_file_ops);
    
    if (!proc_file) {
        pr_err("Failed to create /proc/tsulab\n");
        return -ENOMEM;
    }

    return 0; // Успех
}

// Функция завершения (вызывается при rmmod)
static void __exit tsulab_exit(void) 
{
    proc_remove(proc_file);
    pr_info("TSU close this module!\n");
}

// Регистрация точек входа и выхода
module_init(tsulab_init);
module_exit(tsulab_exit);

MODULE_LICENSE("GPL");
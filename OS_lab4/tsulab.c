#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <linux/workqueue.h>
#include <linux/delay.h>
#include <linux/random.h>
#include <linux/mutex.h>

/* Предопределяемые переменые */
#define NUM_WORKS   5
#define MAX_ACTIVE  2
#define MIN_STAGES  2
#define MAX_STAGES  5
#define MIN_STAGE_MS 1000
#define MAX_STAGE_MS 2000

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 3, 0)
  #define rand_below(n) get_random_u32_below(n)
#else
  #define rand_below(n) prandom_u32_max(n)
#endif

/* Структура объекта работы */
struct lab_work {
  struct work_struct work;
  unsigned int id;
  unsigned int stages;
  unsigned int stage_ms;
  unsigned int completed;
};

static struct lab_work *items[NUM_WORKS];
static struct workqueue_struct *queue;
static DEFINE_MUTEX(items_lock);

static struct proc_dir_entry *proc_file;

static ssize_t procfile_read(struct file *file, char __user *buffer,
                             size_t buffer_length, loff_t *offset)
{
    char buf[512];
    int off = 0, i, n;
    size_t length;

    if (*offset != 0)
        return 0;

    off += snprintf(buf + off, sizeof(buf) - off,
                    "tsulab workqueue: %u works, max_active=%u\n",
                    NUM_WORKS, MAX_ACTIVE);
    mutex_lock(&items_lock);
    for (i = 0; i < NUM_WORKS && off < (int)sizeof(buf) - 1; ++i)
        off += snprintf(buf + off, sizeof(buf) - off,
                        "  work %u: stage %u/%u\n",
                        items[i]->id, items[i]->completed, items[i]->stages);
    mutex_unlock(&items_lock);
    length = min((size_t)off, buffer_length);
    if (copy_to_user(buffer, buf, length))
        return -EFAULT;
    *offset += length;
    return length;
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 6, 0)
static const struct proc_ops proc_file_ops = { .proc_read = procfile_read, };
#else
static const struct file_operations proc_file_ops = { .read = procfile_read, };
#endif

/* ===== Обработчик работы (слайды 8–10): серия последовательных этапов ===== */
static void lab_work_handler(struct work_struct *work)
{
    struct lab_work *item = container_of(work, struct lab_work, work);
    unsigned int stage;

    pr_info("work %u started: %u stages, %u ms/stage\n",
            item->id, item->stages, item->stage_ms);

    for (stage = 0; stage < item->stages; ++stage) {
        pr_info("work %u: stage %u/%u\n",
                item->id, stage + 1, item->stages);
        msleep(item->stage_ms);
        mutex_lock(&items_lock);
        item->completed = stage + 1;
        mutex_unlock(&items_lock);
    }
    pr_info("work %u finished\n", item->id);
}

/* Инициализация: создать очередь и поставить работы */
static int __init tsulab_init(void)
{
    int i;
    pr_info("Welcome to the Tomsk State University\n");

    proc_file = proc_create("tsulab", 0644, NULL, &proc_file_ops);
    if (!proc_file)
        return -ENOMEM;

    /* Очередь */
    queue = alloc_workqueue("tsulab_wq", WQ_UNBOUND, MAX_ACTIVE);
    if (!queue) {
        proc_remove(proc_file);
        return -ENOMEM;
    }

    /* Постановка работ */
    for (i = 0; i < NUM_WORKS; ++i) {
        items[i] = kmalloc(sizeof(*items[i]), GFP_KERNEL);
        if (!items[i]) {
            int j;
            for (j = 0; j < i; ++j) {
                cancel_work_sync(&items[j]->work);
                kfree(items[j]);
                items[j] = NULL;
            }
        }
        items[i]->id        = i + 1;
        items[i]->stages    = MIN_STAGES + rand_below(MAX_STAGES - MIN_STAGES + 1);
        items[i]->stage_ms  = MIN_STAGE_MS + rand_below(MAX_STAGE_MS - MIN_STAGE_MS + 1);
        items[i]->completed = 0;

        INIT_WORK(&items[i]->work, lab_work_handler);
        queue_work(queue, &items[i]->work);
    }

    pr_info("tsulab: %u works queued to own workqueue\n", NUM_WORKS);
    return 0;   /* init завершается немедленно (требование) */
}

/* ===== Выгрузка: отменить/дождаться -> destroy -> proc_remove (слайды 20–22) ===== */
static void __exit tsulab_exit(void)
{
    int i, finished = 0, cancelled = 0;

    /* Отмена/ожидание работы */
    for (i = 0; i < NUM_WORKS; ++i) {
        if (!items[i])
            continue;
        cancel_work_sync(&items[i]->work);
        if (items[i]->completed == items[i]->stages)
            finished++;
        else
            cancelled++;
        pr_info("work %u: %s (stage %u/%u)\n",
                items[i]->id,
                items[i]->completed == items[i]->stages ? "finished" : "cancelled",
                items[i]->completed, items[i]->stages);
    }

    /* Уничтожение очереди*/
    flush_workqueue(queue);
    destroy_workqueue(queue);

    proc_remove(proc_file);

    mutex_lock(&items_lock);
    for (i = 0; i < NUM_WORKS; ++i) {
        if (items[i]) {
            kfree(items[i]);
            items[i] = NULL;
        }
    }
    mutex_unlock(&items_lock);

    /* 4. Итоговая информация о завершении/отмене всех работ (требование) */
    pr_info("tsulab: all works done -> finished=%d cancelled=%d\n", finished, cancelled);
    pr_info("Tomsk State University forever!\n");
}

module_init(tsulab_init);
module_exit(tsulab_exit);
MODULE_LICENSE("GPL");

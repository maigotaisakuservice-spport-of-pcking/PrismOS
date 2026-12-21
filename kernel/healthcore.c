/* PrismOS - health log core (pure logic). */
#include "healthcore.h"

void health_init(health_list *list) {
    if (list != NULL) {
        list->count = 0;
        list->goal_weight10 = 0;
    }
}

static int health_date_valid(int date) {
    int y = date / 10000;
    int m = (date / 100) % 100;
    int d = date % 100;
    return y >= 1900 && y <= 2200 && m >= 1 && m <= 12 &&
           d >= 1 && d <= 31;
}

int health_put(health_list *list, int date, int weight10,
               int systolic, int diastolic, int temp10,
               int steps) {
    if (list == NULL || !health_date_valid(date) ||
        weight10 < 0 || weight10 > 5000 ||
        systolic < 0 || systolic > 300 ||
        diastolic < 0 || diastolic > 300 ||
        temp10 < 0 || temp10 > 500 ||
        steps < 0 || steps > 200000) {
        return -1;
    }
    for (int i = 0; i < list->count; i++) {
        if (list->entries[i].date == date) {
            list->entries[i].weight10 = weight10;
            list->entries[i].systolic = systolic;
            list->entries[i].diastolic = diastolic;
            list->entries[i].temp10 = temp10;
            list->entries[i].steps = steps;
            return i;
        }
    }
    if (list->count >= HEALTH_MAX) {
        return -1;
    }
    int pos = list->count;
    while (pos > 0 && list->entries[pos - 1].date > date) {
        list->entries[pos] = list->entries[pos - 1];
        pos--;
    }
    list->entries[pos].date = date;
    list->entries[pos].weight10 = weight10;
    list->entries[pos].systolic = systolic;
    list->entries[pos].diastolic = diastolic;
    list->entries[pos].temp10 = temp10;
    list->entries[pos].steps = steps;
    list->count++;
    return pos;
}

int health_remove(health_list *list, int index) {
    if (list == NULL || index < 0 || index >= list->count) {
        return -1;
    }
    for (int i = index; i + 1 < list->count; i++) {
        list->entries[i] = list->entries[i + 1];
    }
    list->count--;
    return 0;
}

const health_entry *health_latest(const health_list *list) {
    if (list == NULL || list->count == 0) {
        return NULL;
    }
    return &list->entries[list->count - 1];
}

static int health_avg(const health_list *list, int field) {
    long sum = 0;
    int n = 0;
    for (int i = 0; i < list->count; i++) {
        const health_entry *e = &list->entries[i];
        int v = field == 0   ? e->weight10
                : field == 1 ? e->systolic
                : field == 2 ? e->diastolic
                : field == 3 ? e->temp10
                             : e->steps;
        if (v > 0) {
            sum += v;
            n++;
        }
    }
    return n > 0 ? (int)(sum / n) : 0;
}

void health_averages(const health_list *list,
                     int *weight10, int *systolic,
                     int *diastolic, int *temp10,
                     int *steps) {
    if (list == NULL) {
        return;
    }
    if (weight10 != NULL) *weight10 = health_avg(list, 0);
    if (systolic != NULL) *systolic = health_avg(list, 1);
    if (diastolic != NULL) *diastolic = health_avg(list, 2);
    if (temp10 != NULL) *temp10 = health_avg(list, 3);
    if (steps != NULL) *steps = health_avg(list, 4);
}

int health_goal_diff(const health_list *list) {
    const health_entry *latest = health_latest(list);
    if (latest == NULL || list->goal_weight10 <= 0 ||
        latest->weight10 <= 0) {
        return 0;
    }
    return latest->weight10 - list->goal_weight10;
}

static int health_append(char *buf, size_t cap, int pos,
                         const char *s) {
    while (*s != '\0') {
        if (pos + 1 < (int)cap) {
            buf[pos] = *s;
        }
        pos++;
        s++;
    }
    return pos;
}

static int health_append_num(char *buf, size_t cap, int pos,
                             int v) {
    char tmp[16];
    int n = 0;
    char rev[16];
    int r = 0;
    if (v == 0) {
        rev[r++] = '0';
    }
    while (v > 0) {
        rev[r++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (r > 0) {
        tmp[n++] = rev[--r];
    }
    tmp[n] = '\0';
    return health_append(buf, cap, pos, tmp);
}

int health_serialize(const health_list *list, char *buf,
                     size_t cap) {
    if (list == NULL || buf == NULL || cap == 0) {
        return -1;
    }
    int pos = health_append(buf, cap, 0, "goal\t");
    pos = health_append_num(buf, cap, pos,
                            list->goal_weight10);
    pos = health_append(buf, cap, pos, "\n");
    for (int i = 0; i < list->count; i++) {
        const health_entry *e = &list->entries[i];
        pos = health_append_num(buf, cap, pos, e->date);
        pos = health_append(buf, cap, pos, "\t");
        pos = health_append_num(buf, cap, pos, e->weight10);
        pos = health_append(buf, cap, pos, "\t");
        pos = health_append_num(buf, cap, pos, e->systolic);
        pos = health_append(buf, cap, pos, "\t");
        pos = health_append_num(buf, cap, pos, e->diastolic);
        pos = health_append(buf, cap, pos, "\t");
        pos = health_append_num(buf, cap, pos, e->temp10);
        pos = health_append(buf, cap, pos, "\t");
        pos = health_append_num(buf, cap, pos, e->steps);
        pos = health_append(buf, cap, pos, "\n");
    }
    int end = pos < (int)cap - 1 ? pos : (int)cap - 1;
    buf[end] = '\0';
    return end;
}

static int health_parse_int(const char **p) {
    int v = 0;
    int any = 0;
    while (**p >= '0' && **p <= '9') {
        v = v * 10 + (**p - '0');
        (*p)++;
        any = 1;
    }
    return any ? v : -1;
}

int health_parse(health_list *list, const char *text,
                 size_t len) {
    if (list == NULL || text == NULL) {
        return -1;
    }
    health_init(list);
    size_t pos = 0;
    while (pos < len) {
        char line[128];
        size_t n = 0;
        while (pos < len && text[pos] != '\n') {
            if (text[pos] != '\r' && n + 1 < sizeof(line)) {
                line[n++] = text[pos];
            }
            pos++;
        }
        if (pos < len) {
            pos++;
        }
        line[n] = '\0';
        if (n == 0) {
            continue;
        }
        if (line[0] == 'g' && line[1] == 'o' &&
            line[2] == 'a' && line[3] == 'l' &&
            line[4] == '\t') {
            const char *p = line + 5;
            int goal = health_parse_int(&p);
            if (goal >= 0) {
                list->goal_weight10 = goal;
            }
            continue;
        }
        const char *p = line;
        int vals[6];
        int ok = 1;
        for (int i = 0; i < 6; i++) {
            vals[i] = health_parse_int(&p);
            if (vals[i] < 0) {
                ok = 0;
                break;
            }
            if (i < 5) {
                if (*p != '\t') {
                    ok = 0;
                    break;
                }
                p++;
            }
        }
        if (ok) {
            health_put(list, vals[0], vals[1], vals[2],
                       vals[3], vals[4], vals[5]);
        }
    }
    return list->count;
}

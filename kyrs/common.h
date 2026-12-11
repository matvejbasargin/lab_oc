#pragma once
// Общие определения: раскладка разделяемой памяти, сообщение и очередь.
#include <errno.h>
#include <semaphore.h>
#include <stdio.h>
#include <string.h>
#include <atomic>
#include <string>

#define SHM_NAME "/chat_min"

constexpr int      MAX_CLIENTS = 8;   // число слотов (клиентов одновременно)
constexpr int      NAME_LEN    = 32;  // логин / имя группы
constexpr int      TEXT_LEN    = 256; // текст сообщения
constexpr unsigned QUEUE_CAP   = 32;  // ёмкость очереди

enum MsgType : unsigned {
    M_LOGIN = 1,  // клиент -> сервер: войти
    M_LOGOUT,     // клиент -> сервер: выйти
    M_PRIVATE,    // личное сообщение (to = логин)
    M_GROUP,      // сообщение в группу (to = имя группы)
    M_CREATE,     // создать группу
    M_JOIN,       // вступить в группу
    M_INFO,       // сервер -> клиент: информация
    M_ERROR,      // сервер -> клиент: ошибка
    M_BYE         // завершить приём сообщений
};

struct Msg {
    unsigned type;
    int slot;              // слот отправителя (куда слать ответ)
    char from[NAME_LEN];
    char to[NAME_LEN];
    char text[TEXT_LEN];
};

// Кольцевая очередь в разделяемой памяти.
// items — занятые ячейки, spaces — свободные, mtx — защита индекса записи.
struct Queue {
    sem_t items, spaces, mtx;
    unsigned head, tail;
    Msg buf[QUEUE_CAP];
};

struct Slot {
    std::atomic<int> used;  // 1 — слот занят клиентом
    Queue s2c;              // сервер -> клиент
};

// Всё содержимое объекта shared memory.
struct Shared {
    Queue inbox;            // клиенты -> сервер (общая очередь для всех)
    Slot slots[MAX_CLIENTS];
};

inline void put(char* dst, size_t n, const std::string& s) {
    snprintf(dst, n, "%s", s.c_str());
}

inline void queue_init(Queue* q) {
    sem_init(&q->items, 1, 0);
    sem_init(&q->spaces, 1, QUEUE_CAP);
    sem_init(&q->mtx, 1, 1);
    q->head = q->tail = 0;
}

// block = true: ждать место; false: если очередь полна, вернуть false.
inline bool queue_push(Queue* q, const Msg& m, bool block) {
    if (block) {
        while (sem_wait(&q->spaces) == -1 && errno == EINTR) {}
    } else if (sem_trywait(&q->spaces) == -1) {
        return false;
    }
    while (sem_wait(&q->mtx) == -1 && errno == EINTR) {}
    q->buf[q->tail % QUEUE_CAP] = m;
    q->tail++;
    sem_post(&q->mtx);
    sem_post(&q->items);
    return true;
}

// Ждёт сообщение. false — ожидание прервано сигналом.
inline bool queue_pop(Queue* q, Msg& m) {
    if (sem_wait(&q->items) == -1) return false;
    m = q->buf[q->head % QUEUE_CAP];
    q->head++;
    sem_post(&q->spaces);
    return true;
}

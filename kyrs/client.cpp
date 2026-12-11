// Клиент мгновенных сообщений. Связь с сервером — через shared memory (mmap).
#include "common.h"
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <iostream>
#include <sstream>
#include <thread>

static Shared* sh;
static Slot* slot;
static int slot_idx;
static std::string login;
static std::atomic<bool> quitting(false);

static void send_msg(unsigned type, const std::string& to, const std::string& text) {
    Msg m;
    memset(&m, 0, sizeof(m));
    m.type = type;
    m.slot = slot_idx;
    put(m.from, sizeof(m.from), login);
    put(m.to, sizeof(m.to), to);
    put(m.text, sizeof(m.text), text);
    queue_push(&sh->inbox, m, true);
}

// Поток приёма: печатает всё, что сервер положил в нашу очередь.
static void receiver() {
    Msg m;
    while (queue_pop(&slot->s2c, m)) {
        switch (m.type) {
        case M_PRIVATE: printf("[ЛС от %s] %s\n", m.from, m.text); break;
        case M_GROUP:   printf("[группа %s] %s: %s\n", m.to, m.from, m.text); break;
        case M_INFO:    printf("* %s\n", m.text); break;
        case M_ERROR:   printf("! %s\n", m.text); break;
        case M_BYE:
            if (!quitting) { printf("! сервер остановлен\n"); fflush(stdout); _exit(0); }
            return;
        }
        fflush(stdout);
    }
}

// false — выйти.
static bool handle(const std::string& line) {
    std::istringstream iss(line);
    std::string cmd, arg, rest;
    iss >> cmd >> arg;
    std::getline(iss, rest);
    rest.erase(0, rest.find_first_not_of(' '));

    if (cmd == "/quit") return false;
    if ((cmd == "/msg" || cmd == "/g") && !arg.empty() && !rest.empty())
        send_msg(cmd == "/msg" ? M_PRIVATE : M_GROUP, arg, rest);
    else if (cmd == "/create" && !arg.empty()) send_msg(M_CREATE, arg, "");
    else if (cmd == "/join" && !arg.empty())   send_msg(M_JOIN, arg, "");
    else if (!cmd.empty())
        printf("! команды: /msg <логин> <текст>, /create <группа>, /join <группа>, /g <группа> <текст>, /quit\n");
    return true;
}

int main(int argc, char** argv) {
    if (argc < 2 || strchr(argv[1], ' ') || strlen(argv[1]) >= NAME_LEN) {
        fprintf(stderr, "Использование: %s <логин без пробелов, до %d символов>\n", argv[0], NAME_LEN - 1);
        return 1;
    }
    login = argv[1];

    int fd = shm_open(SHM_NAME, O_RDWR, 0600);
    if (fd == -1) { fprintf(stderr, "Ошибка: сервер не запущен\n"); return 1; }
    sh = (Shared*)mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (sh == MAP_FAILED) { perror("mmap"); return 1; }

    // занять свободный слот (атомарно, чтобы два клиента не взяли один и тот же)
    slot_idx = -1;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        int expected = 0;
        if (sh->slots[i].used.compare_exchange_strong(expected, 1)) { slot_idx = i; break; }
    }
    if (slot_idx < 0) { fprintf(stderr, "Ошибка: нет свободных мест\n"); return 1; }
    slot = &sh->slots[slot_idx];
    queue_init(&slot->s2c);

    // вход: ждём от сервера ответ «ок» или «логин занят»
    send_msg(M_LOGIN, "", "");
    Msg reply;
    queue_pop(&slot->s2c, reply);
    if (reply.type == M_ERROR) {
        fprintf(stderr, "Ошибка: %s\n", reply.text);
        slot->used = 0;
        return 1;
    }
    printf("* %s\n", reply.text);
    fflush(stdout);

    std::thread rx(receiver);
    std::string line;
    while (std::getline(std::cin, line))        // конец ввода (Ctrl+D) тоже выход
        if (!handle(line)) break;

    quitting = true;
    send_msg(M_LOGOUT, "", "");
    Msg bye;
    memset(&bye, 0, sizeof(bye));
    bye.type = M_BYE;
    queue_push(&slot->s2c, bye, false);         // будим поток приёма
    rx.join();
    slot->used = 0;
    munmap(sh, sizeof(Shared));
    close(fd);
    return 0;
}

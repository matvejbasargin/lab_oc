// Сервер мгновенных сообщений. Связь с клиентами — через shared memory (mmap).
#include "common.h"
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#include <map>
#include <set>

static volatile sig_atomic_t running = 1;
static void on_signal(int) { running = 0; }

static Shared* sh;
static std::map<std::string, int> users;                      // логин -> слот
static std::map<std::string, std::set<std::string>> groups;   // группа -> логины

static bool send_to(int slot, unsigned type, const std::string& from,
                    const std::string& to, const std::string& text) {
    Msg m;
    memset(&m, 0, sizeof(m));
    m.type = type;
    put(m.from, sizeof(m.from), from);
    put(m.to, sizeof(m.to), to);
    put(m.text, sizeof(m.text), text);
    return queue_push(&sh->slots[slot].s2c, m, false);  // не блокируем сервер
}

static void process(const Msg& m) {
    if (m.slot < 0 || m.slot >= MAX_CLIENTS) return;
    std::string me = m.from, to = m.to, text = m.text;
    int slot = m.slot;

    switch (m.type) {
    case M_LOGIN:
        if (users.count(me)) {
            send_to(slot, M_ERROR, "", "", "логин уже занят");
        } else {
            users[me] = slot;
            send_to(slot, M_INFO, "", "", "вы вошли как " + me);
            printf("%s подключился (слот %d)\n", me.c_str(), slot);
        }
        break;
    case M_LOGOUT:
        for (auto& g : groups) g.second.erase(me);
        users.erase(me);
        printf("%s отключился\n", me.c_str());
        break;
    case M_PRIVATE: {
        auto u = users.find(to);
        if (u == users.end()) send_to(slot, M_ERROR, "", "", "пользователь «" + to + "» не в сети");
        else send_to(u->second, M_PRIVATE, me, to, text);
        break;
    }
    case M_GROUP: {
        auto g = groups.find(to);
        if (g == groups.end()) { send_to(slot, M_ERROR, "", "", "группы «" + to + "» нет"); break; }
        if (!g->second.count(me)) { send_to(slot, M_ERROR, "", "", "вы не состоите в группе «" + to + "»"); break; }
        for (const auto& member : g->second) {
            auto u = users.find(member);
            if (member != me && u != users.end()) send_to(u->second, M_GROUP, me, to, text);
        }
        break;
    }
    case M_CREATE:
        if (groups.count(to)) { send_to(slot, M_ERROR, "", "", "группа «" + to + "» уже есть"); break; }
        groups[to].insert(me);
        send_to(slot, M_INFO, "", "", "группа «" + to + "» создана");
        break;
    case M_JOIN: {
        auto g = groups.find(to);
        if (g == groups.end()) { send_to(slot, M_ERROR, "", "", "группы «" + to + "» нет"); break; }
        g->second.insert(me);
        send_to(slot, M_INFO, "", "", "вы вступили в группу «" + to + "»");
        break;
    }
    }
}

int main() {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;          // без SA_RESTART: sem_wait прерывается сигналом
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    int fd = shm_open(SHM_NAME, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd == -1) {
        fprintf(stderr, "Ошибка: shm_open (сервер уже запущен? удалите /dev/shm%s)\n", SHM_NAME);
        return 1;
    }
    if (ftruncate(fd, sizeof(Shared)) == -1) {
        perror("ftruncate");
        close(fd); shm_unlink(SHM_NAME);
        return 1;
    }
    sh = (Shared*)mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (sh == MAP_FAILED) {
        perror("mmap");
        close(fd); shm_unlink(SHM_NAME);
        return 1;
    }
    memset((void*)sh, 0, sizeof(Shared));
    queue_init(&sh->inbox);
    printf("сервер запущен, слотов: %d\n", MAX_CLIENTS);

    Msg m;
    while (running) {
        if (!queue_pop(&sh->inbox, m)) continue;   // прервано сигналом — проверим running
        process(m);
    }

    for (const auto& u : users) send_to(u.second, M_BYE, "", "", "");
    munmap(sh, sizeof(Shared));
    close(fd);
    shm_unlink(SHM_NAME);
    printf("сервер остановлен\n");
    return 0;
}

"""Запускать из IHW-5. Каждый сценарий получает отдельный порт."""
import os
import socket
import struct
import subprocess as sp
import time
import signal
from pathlib import Path

out = Path(os.environ["TEST_OUT"])
children = []
host = "127.0.0.1"


def launch(role, name, *args):
    path = out / (name + ".txt")
    with path.open("w") as f:
        p = sp.Popen(["./cannibals_" + role, "-a", host, "-p", str(port),
                      *map(str, args)], stdout=f, stderr=sp.STDOUT)
    p.path = path
    children.append(p)
    return p


def until(p, text):
    deadline = time.monotonic() + 5
    while text not in p.path.read_text():
        assert p.poll() is None and time.monotonic() < deadline, (p.path, text)
        time.sleep(.02)


def start(name, n, meals, *args):
    global port
    with socket.socket(type=socket.SOCK_DGRAM) as s:
        s.bind((host, 0))
        port = s.getsockname()[1]
    server = launch("server", name, "-n", n, "-m", meals, "-c", 2, "-t", "0:0",
                    "-k", "0:0", "-r", 6, "-l", "", *args)
    until(server, "UDP")
    return server


def finish(server, expected):
    for p in children:
        assert p.wait(timeout=6) == 0, p.path
    children.clear()
    log = server.path.read_text()
    assert expected in log, log
    print(server.path.stem, log.splitlines()[-1], flush=True)


try:
    for args in (["-n", "0"], ["-p", "65536"], ["-k", "1:2x"], ["-t", "3:2"]):
        assert sp.run(["./cannibals_server", *args], stdout=sp.DEVNULL).returncode == 1
    for name, supply, expected in [
            ("basic", 0, "все сыты, съедено 6, наполнений 3, осталось 0"),
            ("limited", 3, "запас исчерпан, съедено 3, наполнений 2, осталось 0")]:
        srv = start(name, 3, 2, "-s", supply)
        launch("cook", name + "_cook")
        for i in range(1, 4):
            launch("savage", name + str(i), "-i", i)
        finish(srv, expected)
        log = srv.path.read_text()
        assert log.count("будит") == log.count("наполнил")
        if not supply:
            for i in range(1, 4):
                assert log.count(f"Дикарь {i} получил") == 2
                personal = (out / f"basic{i}.txt").read_text()
                assert personal.count("получил порцию") == 2 and "завершил питание" in personal

    srv = start("resume", 1, 3, "-k", "300:300", "-t", "300:300")
    a = launch("observer", "watch_a")
    b = launch("observer", "watch_b")
    until(a, "Состояние")
    until(b, "Состояние")
    cook = launch("cook", "old_cook")
    savage = launch("savage", "old_savage", "-i", 1)
    until(a, "начал приготовление")
    until(b, "начал приготовление")
    cook.kill()
    cook.wait()
    children.remove(cook)
    a.terminate()
    a.wait()
    until(srv, "Отключён наблюдатель")
    c = launch("observer", "watch_c")
    until(c, "Состояние")
    launch("cook", "new_cook")
    until(savage, "получил порцию №1")
    savage.terminate()
    savage.wait()
    until(srv, "Отключён дикарь")
    new = launch("savage", "new_savage", "-i", 1)
    until(new, "выполнено 1")
    finish(srv, "все сыты, съедено 3, наполнений 2, осталось 1")
    assert "STOP" in c.path.read_text() and "STOP" in b.path.read_text()

    srv = start("duplicate", 1, 0)
    launch("cook", "dup_cook")
    with socket.socket(type=socket.SOCK_DGRAM) as s:
        s.connect((host, port))
        s.settimeout(2)
        for action in [0] + [2] * 20:
            s.send(struct.pack("!4I", 1, action, 0, 77))
            assert s.recv(512).startswith(b"STATE")
            time.sleep(.015)
    srv.send_signal(signal.SIGINT)
    finish(srv, "сигнал, съедено 1, наполнений 1, осталось 1")

    srv = start("signal", 1, 0, "-k", "9000:9000")
    obs = launch("observer", "signal_watch")
    until(obs, "Состояние")
    clients = [obs, launch("cook", "signal_cook"), launch("savage", "signal_sav", "-i", 1)]
    until(clients[1], "готовит")
    srv.send_signal(signal.SIGINT)
    finish(srv, "STOP сигнал")
    assert all("STOP сигнал" in p.path.read_text() for p in clients)
finally:
    for p in children:
        if p.poll() is None:
            p.kill()
        p.wait()

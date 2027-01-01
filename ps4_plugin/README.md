# LegoToypad PS4 (GoldHEN Plugin)

GoldHEN `.prx` plugin that emulates the **LEGO Dimensions USB Toy Pad (`0x0E6F:0x0241`)** directly inside *LEGO Dimensions* on a jailbroken PS4 by hooking `libSceUsbd.sprx`, and exposes the standard LegoToypad TCP listener on port **9191**.

Works with the Windows **LegoToypad** companion app (including its built-in phone Web Remote and live LED mirroring).

---

## Установка на PS4 (GoldHEN 2.4b+)

1. Убедитесь, что в настройках GoldHEN на PS4 включён загрузчик плагинов:
   **GoldHEN → Plugin Settings → Enable Plugins Loader** (включено).
2. Подключитесь к PS4 по FTP и скопируйте файл `legotoypad_ps4.prx` в папку:
   ```text
   /data/GoldHEN/plugins/legotoypad_ps4.prx
   ```
3. Откройте `/data/GoldHEN/plugins.ini` и добавьте секцию для вашей версии *LEGO Dimensions*:
   - **Европейская версия (EU — `CUSA01176`):**
     ```ini
     [CUSA01176]
     /data/GoldHEN/plugins/legotoypad_ps4.prx
     ```
   - **Американская версия (US — `CUSA00935`):**
     ```ini
     [CUSA00935]
     /data/GoldHEN/plugins/legotoypad_ps4.prx
     ```
4. Узнайте локальный IP-адрес PS4:
   **Настройки → Сеть → Просмотреть статус соединения → IP-адрес** (например, `192.168.1.42`).
5. Запустите *LEGO Dimensions* на PS4. При успешной загрузке плагина появится системное уведомление:
   `LegoToypad PS4 ready (TCP :9191)`.

---

## Настройка `LegoToypad.exe` на ПК

1. Запустите обновлённый `LegoToypad.exe` один раз, чтобы создался `LegoToypad.ini` (или откройте уже существующий).
2. В секции `[Listener]` укажите IP-адрес вашей PS4:
   ```ini
   [Listener]
   Host=192.168.1.42
   Port=9191
   ```
3. Перезапустите `LegoToypad.exe` — теперь все действия (`Load`, `Move`, `Clear`, зеркалирование LED и управление с телефона через Web Remote) будут отправляться прямо на PS4.

> Чтобы снова играть на локальном ПК-эмуляторе (Cemu / RPCS3 / shadPS4 / Xenia), верните `Host=127.0.0.1`.

---

## Сохранение тегов транспорта и диагностика

- **Сохранение апгрейдов транспорта:** когда игра записывает изменения в тег (команда `0xD3`), плагин сохраняет файл на диск PS4 в `/data/LegoToypad/tags/`.
- **Лог отладки:** при каждом запуске игры плагин пишет подробный лог в:
  ```text
  /data/LegoToypad/debug.log
  ```
  Если игра не видит Toy Pad или возникают ошибки — скачайте этот файл по FTP, по нему сразу видно, какие функции `libSceUsbd` были перехвачены и какие команды отправила игра.
- **Смена порта (опционально):** при желании можно создать `/data/LegoToypad/config.ini` со строкой `Port=9191`.

---

## Сборка из исходников

Сборка автоматизирована в [`.github/workflows/build.yml`](../.github/workflows/build.yml) (job `build_ps4_plugin`, артефакт `legotoypad_ps4`).

Локально на Linux / WSL (с установленными `clang`, `lld`, `llvm`, OpenOrbis PS4 Toolchain и GoldHEN Plugins SDK):

```bash
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis-PS4-Toolchain
export GOLDHEN_SDK=/path/to/GoldHEN_Plugins_SDK
make -C "$GOLDHEN_SDK"
make -C ps4_plugin
```

Готовый файл: `ps4_plugin/bin/legotoypad_ps4.prx`.

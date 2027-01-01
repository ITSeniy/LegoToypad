# LegoToypad PS4 (GoldHEN Plugin + Native DualShock 4 Overlay)

GoldHEN `.prx` plugin that emulates the **LEGO Dimensions USB Toy Pad (`0x0E6F:0x0241`)** directly inside *LEGO Dimensions* on a jailbroken PS4 — with a **built-in native DualShock 4 overlay** containing all 30 franchises and 315 characters/vehicles (no PC required!), plus the standard LegoToypad TCP listener on port **9191** for optional PC/phone control.

---

## Установка на PS4 (GoldHEN 2.4b+)

1. Включите загрузчик плагинов в настройках GoldHEN:
   **GoldHEN → Plugin Settings → Enable Plugins Loader**.
2. Скопируйте один файл `legotoypad_ps4.prx` по FTP в:
   ```text
   /data/GoldHEN/plugins/legotoypad_ps4.prx
   ```
   *(Все 315 фигурок и машин уже вшиты внутрь `.prx` — никаких дополнительных файлов копировать не нужно!)*
3. Добавьте в `/data/GoldHEN/plugins.ini`:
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
4. Запустите *LEGO Dimensions*. Появятся уведомления:
   - `LegoToypad PS4: USB hooked (39/39)`
   - `LegoToypad Overlay ready: press L3 + R3`
   - `LegoToypad PS4 ready (TCP :9191)`

---

## Управление нативным оверлеем (DualShock 4)

- **Открыть / закрыть оверлей:** нажмите одновременно **`L3 + R3`** (оба стика).
  Пока оверлей открыт, ввод контроллера перехватывается и не уходит в игру.
- **На экране Toy Pad (7 слотов + живая подсветка LED):**
  - `Крестовина / Левый стик` — выбор слота (3 / 1 / 3)
  - **`Крестик (X)`** — выбрать и поставить персонажа / транспорт на слот
  - **`Квадрат (□)`** — перенести фигурку на другой слот (поддержка головоломок с кейстоунами!)
  - **`Треугольник (△)`** — убрать фигурку со слота
  - **`R1`** — быстрый список всех персонажей по алфавиту
  - **`OPTIONS`** — переключить автозакрытие оверлея после установки фигурки (`AUTO-CLOSE: ON/OFF`)
  - **`Круг (O)`** или **`L3 + R3`** — вернуться в игру

---

## Опционально: управление с ПК (`LegoToypad.exe`) или телефона

TCP-слушатель на порту `9191` работает параллельно с оверлеем. Если хотите управлять с ПК или телефона:
1. В `LegoToypad.ini` на ПК укажите IP-адрес PS4:
   ```ini
   [Listener]
   Host=192.168.x.x
   Port=9191
   ```
2. Все действия синхронизируются с нативным оверлеем в реальном времени.

---

## Сохранение транспорта и диагностика

- **Апгрейды транспорта** автоматически сохраняются в `/data/LegoToypad/tags/`.
- **Лог отладки:** `/data/LegoToypad/debug.log`.

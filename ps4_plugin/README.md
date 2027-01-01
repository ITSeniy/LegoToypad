# LegoToypad PS4 (GoldHEN Plugin + Native DualShock 4 Overlay)

GoldHEN `.prx` plugin that emulates the **LEGO Dimensions USB Toy Pad (`0x0E6F:0x0241`)** directly inside *LEGO Dimensions* on a jailbroken PS4 — with a **built-in native DualShock 4 overlay** matching the visual design of Windows *LegoToypad* (wallpapers, glass Toy Pad skins, 30 franchise logos, 315 circular portraits with colored rings, smooth anti-aliased SF Pro font, and DualShock 4 icons), plus the standard TCP listener on port **9191** for optional PC/phone control.

---

## Установка на PS4 (GoldHEN 2.4b+)

1. Включите загрузчик плагинов в настройках GoldHEN:
   **GoldHEN → Plugin Settings → Enable Plugins Loader**.
2. Скопируйте плагин по FTP в:
   ```text
   /data/GoldHEN/plugins/legotoypad_ps4.prx
   ```
3. Для полного графического интерфейса 1-в-1 с Windows-версией (обои, скины Toy Pad, 30 логотипов миров, 315 портретов, гладкий шрифт и иконки DualShock 4) скопируйте файл `assets.pak` по FTP в:
   ```text
   /data/LegoToypad/assets.pak
   ```
   *(Если `assets.pak` не скопирован, плагин всё равно работает — автоматически включится встроенный векторный интерфейс.)*
4. Добавьте в `/data/GoldHEN/plugins.ini`:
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
5. Запустите *LEGO Dimensions*. Появятся уведомления:
   - `LegoToypad PS4: USB hooked (39/39)`
   - `LegoToypad Overlay ready: press L3 + R3`
   - `LegoToypad PS4 ready (TCP :9191)`

---

## Управление нативным оверлеем (DualShock 4)

- **Открыть / закрыть оверлей:** нажмите одновременно **`L3 + R3`** (оба стика).
  Пока оверлей открыт, ввод контроллера перехватывается и не уходит в игру.
- **На экране Toy Pad (7 слотов + живая подсветка LED):**
  - `Крестовина / Левый стик` — выбор слота (3 / 1 / 3)
  - **`Крестик (X)`** — открыть панель действий слота (`Load` / `Move` / `Clear`, как в Windows-версии)
  - **`Квадрат (□)`** — быстро перенести фигурку на другой слот (поддержка головоломок с кейстоунами!)
  - **`Треугольник (△)`** или **`L1`** — быстро убрать фигурку со слота
  - **`R1`** — быстрый список всех персонажей по алфавиту
  - **`OPTIONS`** — переключить автозакрытие оверлея после установки фигурки (`Auto-Close: ON/OFF`)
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

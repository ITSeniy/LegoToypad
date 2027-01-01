# LegoToypad PS4 (GoldHEN Plugin + Native DualShock 4 Overlay)

GoldHEN `.prx` plugin that emulates the **LEGO Dimensions USB Toy Pad (`0x0E6F:0x0241`)** directly inside *LEGO Dimensions* on a jailbroken PS4 — with a **built-in native DualShock 4 overlay** achieving full visual & functional parity with Windows *LegoToypad*, plus the standard TCP listener on port **9191** for optional PC/phone control.

---

## Возможности оверлея PS4
- **Полная графика Windows `LegoToypad` (`assets.pak`):** 8 обоев (`1280×720`), 3 скина Toy Pad (`Default` / `Old` / `Plain`), все 30 логотипов миров, все 315 круглых портретов с цветными кольцами, все 101 иконка способностей, сглаженный шрифт `SF Pro` и иконки DualShock 4.
- **Сортировки (`L1` / `R1`):** `Default` (все 30 миров + Избранное), `Favorites`, `Starter` (стартовый набор), `Year 1`, `Year 2`, `Abilities` (браузер способностей с фильтром категорий по `△`) и `All Characters`.
- **Мульти-сборки транспорта (`+`):** все 80 семейств транспорта сгруппированы (Build 1 + кнопка `+` для выбора 1/2/3 сборки).
- **Способности (`R2` удержание):** удерживайте `R2` на занятом слоте Toy Pad, в ростере или в выборе сборок транспорта, чтобы мгновенно увидеть все способности фигурки.
- **Избранное (`△`):** добавляйте любимых персонажей и транспорт в избранное (золотая звезда на портрете, сохраняется между запусками).
- **Экран настроек (`△` на экране Toy Pad):** выбор обоев, скина Toy Pad, включение/выключение LED Mirror, 6-секундный тест LED Demo, Fast Loading (автозакрытие), сохранение апгрейдов транспорта, очистка всех 7 слотов, смена комбинации открытия и смена Confirm/Back (`X/O` или `O/X`). Все настройки и избранное сохраняются в `/data/LegoToypad/settings.ini`.

---

## Установка на PS4 (GoldHEN 2.4b+)

1. Включите загрузчик плагинов в настройках GoldHEN:
   **GoldHEN → Plugin Settings → Enable Plugins Loader**.
2. Скопируйте 2 файла по FTP:
   - `legotoypad_ps4.prx` → `/data/GoldHEN/plugins/legotoypad_ps4.prx`
   - `assets.pak` → `/data/LegoToypad/assets.pak`
   *(Если `assets.pak` не скопирован, плагин всё равно работает — автоматически включится встроенный векторный интерфейс.)*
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
4. Запустите *LEGO Dimensions*.

---

## Управление нативным оверлеем (DualShock 4)

- **Открыть / закрыть оверлей:** **`L3 + R3`** (можно сменить в Настройках).
- **На экране Toy Pad:**
  - `Крестовина / Левый стик` — выбор слота (3 / 1 / 3)
  - **`Крестик (X)`** — открыть панель действий слота (`Load` / `Move` / `Clear`)
  - **`Квадрат (□)`** — быстро перенести фигурку на другой слот (поддержка кейстоунов)
  - **`L1`** — быстро убрать фигурку со слота
  - **`R1`** — быстро открыть выбор персонажа
  - **`Треугольник (△)`** — открыть **Настройки**
  - **`R2` (удерживать)** — просмотр способностей фигурки на выбранном слоте
  - **`Круг (O)`** — закрыть оверлей / отменить перенос
- **На экране Франшиз / Способностей:**
  - **`L1` / `R1`** — переключение сортировки (`Default` / `Favorites` / `Starter` / `Year 1` / `Year 2` / `Abilities` / `All Characters`)
  - **`Треугольник (△)`** *(в режиме Abilities)* — фильтр категории способностей (`All` / `Common` / `Uncommon` / `Exclusive` / `Vehicular` / `One-Timed`)
- **На экране Ростера / Мульти-сборок (`+`):**
  - **`Крестик (X)`** — поставить фигурку или открыть выбор сборок (`+`)
  - **`Треугольник (△)`** — добавить/убрать из Избранного
  - **`R2` (удерживать)** — просмотр способностей выбранной фигурки

---

## Файлы данных на PS4

- `/data/LegoToypad/assets.pak` — графические ресурсы и шрифты
- `/data/LegoToypad/settings.ini` — сохранённые настройки и избранное
- `/data/LegoToypad/tags/` — сохранённые апгрейды транспорта
- `/data/LegoToypad/debug.log` — лог отладки

# 6WB · OpenSpeedcam

[English](#english) · [Русский](#русский)

## English

### Setup

1. Select **Settings → Cluster & HUD → HUD profiles → 6WB**. If iDrive prompts you to restart the app after switching profiles, restart it.
2. Save your [OpenSpeedcam export](https://openspeedcam.net/export) as `cameras.txt` alongside `nbt-aad`. For manual installations, use `/opt/aa/cameras.txt`. For NBTApps, use `/var/opt/nbtapp/apps/com.github.sq00ky.android-auto/cameras.txt`.
3. Open **Settings → Cluster & HUD → Speed camera warnings**. Check **Enable speed camera warnings** and select **1000 m**, **500 m** or **300 m**. Warnings are off by default, with **500 m** selected. Both settings take effect immediately and persist across restarts.
4. Enable USB logging and search for `[Camera]`, `6WB camera` and `[HudTerm] 6wb camera`. Commands and replies confirm communication with the instrument cluster. Check the actual graphics in the vehicle.

### Database format and updates

Use a [seven-column CSV](cameras.example.txt) with a decimal point. The older space-delimited ExtendedHUD format is unsupported. The app loads the file in the background and checks its size and modification time every five seconds. To update the database, finish writing a temporary copy before renaming it to `cameras.txt`. If a read fails, the app keeps the previous database. Deleting the file clears the database.

| Field | Meaning |
|---|---|
| IDX | Unique record ID |
| X, Y | Longitude and latitude, respectively |
| TYPE | 1 — fixed camera · 2 — traffic signal camera · 3 — red light camera · 4 — section control · 5 — mobile camera |
| SPEED | Speed limit in km/h. A value of 0 hides the speed limit sign |
| DIRTYPE | 0 — any heading · 1 — one direction · 2 — both directions |
| DIRECTION | Vehicle heading measured clockwise from north, 0–359° |

For `DIRTYPE=0`, the last field may be empty. For `DIRTYPE=2`, the detector accepts the specified heading and its opposite. The file does not indicate whether a camera photographs vehicles from behind. Check the heading convention and camera types against a known camera in your export. Section control triggers a warning at the recorded location only. The detector does not calculate average speed.

### How detection works

The detector uses the vehicle’s GPS even when Android Auto uses the phone’s GPS. No active route is required. If heading is unavailable, the detector estimates it after at least 12 m of movement. It clears the warning after four seconds without a fresh position.

The detector looks within ±30° of the direction of travel and up to 60 m to either side. It allows a ±50° difference between the vehicle heading and the camera’s configured direction. If you maintain your heading, the warning can remain active for up to 50 m after passing the camera. Distance is measured along the current heading without matching the vehicle to a road. Bends and parallel roads can cause missed or false warnings.

### 6WB and HUD display

BMW’s built-in route guidance takes priority. During a warning, the camera icon replaces the main maneuver in `0x1F/20`, and the speed limit sign replaces the second arrow in `0x1D/1E`. The distance and unit appear in `0x1B/1C` in meters. The approach bar in `0x35` scales to the selected warning distance. Street names and lane guidance continue to update while Android Auto navigation is active. When the warning ends, the selected **Show directions** mode resumes.

On F30/F31, warnings appear only when the cluster reports a 221×158 surface on `82/00`. On F10/F11, the separate HUD on `82/02` continues to show navigation.

![6WB camera previews](6wb-cameras-preview.png)

## Русский

### Настройка

1. Выберите **Settings → Cluster & HUD → HUD profiles → 6WB**. Если iDrive предложит перезапустить приложение после смены профиля, выполните перезапуск.
2. Поместите выгрузку [OpenSpeedcam](https://openspeedcam.net/export) под именем `cameras.txt` рядом с `nbt-aad`. Для ручной установки это `/opt/aa/cameras.txt`, для NBTApps — `/var/opt/nbtapp/apps/com.github.sq00ky.android-auto/cameras.txt`.
3. Откройте **Settings → Cluster & HUD → Speed camera warnings**. Включите **Enable speed camera warnings** и выберите **1000 m**, **500 m** или **300 m**. По умолчанию предупреждения выключены, выбрано 500 м. Обе настройки сохраняются и применяются без перезапуска.
4. Для проверки включите запись логов на USB. Ищите строки `[Camera]`, `6WB camera` и `[HudTerm] 6wb camera`. Команды и ответы подтверждают обмен с приборкой. Видимость графики проверяется на автомобиле.

### Формат и обновление базы

Используйте [семиколоночный CSV](cameras.example.txt) с десятичной точкой. Старая база ExtendedHUD с разделением пробелами несовместима. Загрузка выполняется в фоне, изменение размера или времени записи проверяется каждые 5 секунд. При замене файла лучше использовать переименование полностью записанной копии. При ошибке чтения остаётся предыдущая база, при удалении файла она очищается.

| Поле | Значение |
|---|---|
| IDX | Уникальный номер записи |
| X, Y | Долгота и широта соответственно |
| TYPE | 1 — стационарная камера · 2 — камера на светофоре · 3 — контроль красного сигнала · 4 — контроль участка · 5 — мобильная камера |
| SPEED | Ограничение скорости в км/ч. При значении 0 знак не выводится |
| DIRTYPE | 0 — любой курс · 1 — одно направление · 2 — оба направления |
| DIRECTION | Курс автомобиля по часовой стрелке от севера, 0–359° |

Для `DIRTYPE=0` последний столбец может быть пустым. Для `DIRTYPE=2` учитываются указанный курс и обратный. В файле нет признака съёмки в спину. Интерпретация азимута и типов требует проверки на известной камере конкретной выгрузки. Для контроля участка показывается точка, средняя скорость не вычисляется.

### Работа детектора

Детектор использует GPS автомобиля, даже если для Android Auto выбран GPS телефона. Маршрут не требуется. При отсутствии курса он оценивается по перемещению от 12 м. Без свежей позиции в течение 4 секунд предупреждение снимается. Поиск учитывает направление движения, сектор ±30°, боковой коридор до 60 м и допуск курса ±50°. Выбранная точка удерживается до 50 м после проезда при сохранении курса. Расстояние вычисляется вдоль курса, без привязки к дорожной сети. На изгибах и параллельных дорогах возможны пропуски и ложные срабатывания.

### Отображение на 6WB и HUD

Приоритет имеет штатное ведение BMW. Пиктограмма заменяет манёвр в `0x1F/20`, знак — вторую стрелку в `0x1D/1E`. Метры идут в `0x1B/1C`, шкала `0x35` учитывает заданную дистанцию. Улица и полосы продолжают обновляться при активной навигации. После предупреждения действует выбранный режим **Show directions**. На F30/F31 вывод разрешён только при подтверждённом размере 221×158 на `82/00`. На F10/F11 отдельная проекция `82/02` продолжает показывать навигацию.

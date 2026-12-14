# 6WB · OpenSpeedcam

![6WB camera previews](6wb-cameras-preview.png)

## Настройка

1. Выберите **Settings → Cluster & HUD → HUD profiles → 6WB**. Если iDrive предложит перезапустить приложение после смены профиля, выполните перезапуск.
2. Поместите выгрузку [OpenSpeedcam](https://openspeedcam.net/export) под именем `cameras.txt` рядом с `nbt-aad`. Для ручной установки это `/opt/aa/cameras.txt`, для NBTApps — `/var/opt/nbtapp/apps/com.github.sq00ky.android-auto/cameras.txt`.
3. Откройте **Settings → Cluster & HUD → Speed camera warnings**. Включите **Enable speed camera warnings** и выберите **1000 m**, **500 m** или **300 m**. По умолчанию предупреждения выключены, выбрано 500 м. Изменения вступают в силу без перезапуска.
4. Для проверки включите запись логов на USB. Ищите строки `[Camera]`, `6WB camera` и `[HudTerm] 6wb camera`. Команды и ответы подтверждают обмен с приборкой. Видимость графики проверяется на автомобиле.

Используйте [семиколоночный CSV](cameras.example.txt) с десятичной точкой. Старая база ExtendedHUD с разделением пробелами несовместима. Загрузка выполняется в фоне, изменение размера или времени записи проверяется каждые 5 секунд. При замене файла лучше использовать переименование полностью записанной копии. При ошибке чтения остаётся предыдущая база, при удалении файла она очищается.

| Поле / Field | Значение / Meaning |
|---|---|
| IDX | Уникальный номер / Unique record ID |
| X, Y | Долгота, широта / Longitude, latitude |
| TYPE | 1 стационарная / fixed · 2 на светофоре / traffic signal · 3 красный свет / red light · 4 контроль участка / section · 5 мобильная / mobile |
| SPEED | км/ч / km/h · 0 скрывает знак / no sign |
| DIRTYPE | 0 любой курс / all · 1 один / one · 2 оба / both |
| DIRECTION | Курс автомобиля по часовой стрелке от севера / Vehicle heading clockwise from north, 0–359° |

Для `DIRTYPE=0` последний столбец может быть пустым. Для `DIRTYPE=2` учитываются указанный курс и обратный. В файле нет признака съёмки в спину. Интерпретация азимута и типов требует проверки на известной камере конкретной выгрузки. Для контроля участка показывается точка, средняя скорость не вычисляется.

## Работа

Детектор использует GPS автомобиля, даже если для Android Auto выбран GPS телефона. Маршрут не требуется. При отсутствии курса он оценивается по перемещению от 12 м. Без свежей позиции в течение 4 секунд предупреждение снимается. Поиск учитывает направление движения, сектор ±30°, боковой коридор до 60 м и допуск курса ±50°. Выбранная точка удерживается до 50 м после проезда при сохранении курса. Расстояние вычисляется вдоль курса, без привязки к дорожной сети. На изгибах и параллельных дорогах возможны пропуски и ложные срабатывания.

Приоритет имеет штатное ведение BMW. Пиктограмма заменяет манёвр в `0x1F/20`, знак — вторую стрелку в `0x1D/1E`. Метры идут в `0x1B/1C`, шкала `0x35` учитывает заданную дистанцию. Улица и полосы продолжают обновляться при активной навигации. После предупреждения действует выбранный режим **Show directions**. На F30/F31 вывод разрешён только при подтверждённом размере 221×158 на `82/00`. На F10/F11 отдельная проекция `82/02` продолжает показывать навигацию.

## English

Select **Settings → Cluster & HUD → HUD profiles → 6WB**. Place the [seven-column CSV](cameras.example.txt) named `cameras.txt` beside `nbt-aad`. Open **Settings → Cluster & HUD → Speed camera warnings**, enable warnings and choose 1000, 500 or 300 m. Warnings are off by default and the default range is 500 m. Both settings persist and apply live. The database is checked every five seconds. The space-delimited ExtendedHUD format is unsupported.

The detector uses vehicle GPS independently of the phone GPS setting and works without an AA route. A fix older than four seconds clears the warning. Direction denotes the assumed vehicle heading. Mode 2 includes the opposite course. The file does not specify rear-facing enforcement. Verify the heading convention and category mapping against a known camera. Section cameras trigger point warnings only. Distance follows the current heading, so parallel roads and bends may produce false or missed alerts.

Factory guidance takes priority. The camera, limit, distance and bar temporarily replace the matching cluster elements. AA street and lanes continue to update. The selected **Show directions** mode resumes afterwards. F30/F31 require a measured 221×158 cluster surface. The dedicated F10/F11 HUD keeps its guidance. Search USB logs for `[Camera]` and `[HudTerm] 6wb camera` to check database counts, matches and terminal replies.

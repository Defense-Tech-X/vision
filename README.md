# vision

Минимальный стенд захвата экрана DXGI и трекинга Lucas–Kanade. `vision-host.exe` снимает DXGI output и ROI из `vision-settings`, уменьшает кадр на GPU до Gray8-матрицы из того же файла и публикует последний кадр в triple buffer `Local\VisionFrame`. `vision-client.exe` забирает последний кадр, ищет точки вне областей HUD и публикует последний массив в triple buffer `Local\VisionPoints`.

Это отдельный user-mode контур. Сборка драйвера через EWDK/MSBuild не используется.

## Требования

- Windows 10/11 x64
- MSVC Build Tools (нагрузка C++), Windows SDK, CMake, Ninja, Git
- Полная Visual Studio IDE не нужна

Первая настройка рабочего места:

```powershell
# При установке Build Tools может потребоваться PowerShell от администратора
.\scripts\setup-machine.ps1
```

Скрипт ставит недостающие компоненты через winget и клонирует vcpkg в `tools/vcpkg`. OpenCV (`core`, `imgproc`, `video`) подтягивается при первой сборке из манифеста `vcpkg.json`.

## Сборка

```powershell
.\scripts\build.ps1                # debug, по умолчанию
.\scripts\build.ps1 -Preset release
```

Результаты: `out\<preset>\vision-host.exe` и `out\<preset>\vision-client.exe`. **Для полётов нужен release:** client обрабатывает кадр за 4-6 мс, debug в несколько раз медленнее, а опоздание точек раскачивает дрон.

В Cursor задачи `Setup vision` и `Build vision` описаны в `.vscode` этого каталога. Сборка драйвера виртуального контроллера остаётся в каталоге `control`.

## Запуск

Сначала host, затем client. Остановка: Ctrl+C. **После перезапуска host перезапустить и client:** новый host считает кадры с единицы, а client публикует точки, только пока номер кадра растёт (`SharedPointsWriter::publish`), и молча отбрасывает всё. `points=0` в выводе client об этом не говорит: между полётами точек обычно нет, их вернёт reset в начале полёта.

Host завершается с `DXGI access lost`, когда меняется режим экрана, например просыпается второй монитор.

```powershell
.\out\release\vision-host.exe
.\out\release\vision-client.exe
```

`vision-film.exe <файл> <секунды>` во время полёта пишет то, что видит `vision`: 4 кадра в секунду, по 64 КБ. По этой записи `analysis/film_check.py` проверяет, где дрон был на самом деле.

Если mapping `Local\VisionFrame` ещё не создан, client сообщает об этом и завершается. Массив точек client публикует в `Local\VisionPoints.v5`, до 200 точек. У каждой точки есть идентификатор, координаты и ошибка сопровождения Lucas-Kanade.

Запросы приходят через `Local\VisionTrackRequests.v2` (`common/TrackRequests.hpp`), их шлёт calibrate:

- **reset:** забыть точки и найти новые. Самые контрастные идут первыми.
- **anchor:** запомнить текущую картинку как опорную для всех точек.

**Опорные картинки** (`PointReferences`). От кадра к кадру точка сползает, без сверки за полторы минуты уезжает на 2-3 px, а на большом наклоне уходит из кадра. Поэтому у каждой точки есть окружение в одной из прежних картинок. Картинка перерисовывается на поворот камеры (`CameraTurn`, его дают все точки вместе), и точка ставится туда, где её окружение найдено. Так же находятся потерянные точки, под прежним номером. До anchor опорные картинки обновляются каждые 0.7 с, их не больше четырёх: каждая перерисовывается на каждом кадре, и с десятками картинок client замедлялся до 22-45 кадров в секунду. После anchor картинка постоянна.

Точки ищутся заново только по запросу reset. Между сбросами точки, ушедшие за матрицу или потерянные Lucas-Kanade, не восполняются. Когда теряется последняя, client публикует пустой массив и ждёт следующего сброса.

Адаптер, output, ROI экрана, размер Gray8-матрицы, фокус камеры (`focal_px`, для поворота опорных картинок) и области HUD задаются в `vision-settings` (файл копируется рядом с exe).

**HUD:** надписи и кнопки симулятора стоят на месте, когда сцена движется. `hud_rect=x,y,ширина,высота` в px матрицы закрывает такую область вместе с полем в половину окна Lucas-Kanade: точки там не ищутся, а зашедшая туда точка теряется. Если меняется HUD, ROI или размер матрицы, области надо поправить.

Host при старте печатает список DXGI adapter/output; разрешение выбранного экрана берётся из системы.

## Выводы

- **Точка должна помнить своё место на картинке, а не только прошлый кадр.** Сверка с постоянной опорной картинкой убрала сползание: за 5 минут на ветру место не уплывает.
- **Картинку надо сначала повернуть, потом сравнивать.** Без поворота на наклон камеры точки на больших кренах терялись и не возвращались.
- **Скорость важнее числа опорных картинок.** Точки, опоздавшие на 20-50 мс, раскачивают дрон, поэтому картинок не больше четырёх.
- **Точки на HUD хуже, чем их отсутствие:** они стоят на месте и портят высоту, наклон и масштаб.

## Структура

```
common/SharedFrame.hpp              контракт кадра, triple buffer IPC
common/SharedPoints.hpp             контракт массива точек, triple buffer IPC
common/TrackRequests.hpp            контракт запросов к client
common/VisionSettings.*             vision-settings
common/FlightSignal.hpp             сигнал начала и конца полёта
common/Observation.hpp              данные старого трекера
host/DxgiCaptureService.*           DXGI, shader, staging pool
host/SharedFrameWriter.*            публикация последнего кадра
host/preprocess.hlsl                downsample + Rec.709 grayscale
vision-settings                     adapter, output, ROI, матрица, области HUD
client/SharedFrameReader.*          чтение последнего кадра
client/SharedPointsWriter.*         публикация последнего массива точек
client/HudMask.*                    где нельзя брать точки
client/PointReferences.*            сверка точек с опорными картинками, поиск потерянных
client/CameraTurn.*                 поворот камеры между двумя картинками
client/TrackRequestsServer.*        запросы reset и anchor
client/FeatureTrackingService.*     Shi-Tomasi, Lucas-Kanade
client/ReferenceTracker.*           старый трекер, работает вторым потоком; его данные никто не читает, подлежит удалению
film/main.cpp                       vision-film: запись кадров для проверки
scripts/                            toolchain и сборка
```

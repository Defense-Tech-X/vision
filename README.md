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

Результаты: `out\<preset>\vision-host.exe` и `out\<preset>\vision-client.exe`. **Для полётов нужен release:** client обрабатывает кадр за 1 мс, а debug за 5-9 мс и начинает пропускать кадры.

В Cursor задачи `Setup vision` и `Build vision` описаны в `.vscode` этого каталога. Сборка драйвера виртуального контроллера остаётся в каталоге `control`.

## Запуск

Сначала host, затем client. Остановка: Ctrl+C.

```powershell
.\out\release\vision-host.exe
.\out\release\vision-client.exe
```

`vision-film.exe <файл> <секунды>` во время полёта пишет то, что видит `vision`: 4 кадра в секунду, по 64 КБ. По этой записи `analysis/film_check.py` проверяет, где дрон был на самом деле.

Если mapping `Local\VisionFrame` ещё не создан, client сообщает об этом и завершается. Массив точек client публикует в `Local\VisionPoints.v5`, до 200 точек. У каждой точки есть идентификатор, координаты и ошибка сопровождения Lucas-Kanade.

Запросы приходят через `Local\VisionTrackRequests.v2` (`common/TrackRequests.hpp`), их шлёт calibrate:

- **reset:** забыть точки и найти новые. Самые контрастные идут первыми.
- **anchor:** запомнить текущую картинку. После этого каждая точка на каждом кадре сверяется со своим куском этой картинки (`ReferencePatches`) и не сползает. Без этого за полторы минуты точки уезжали на 2-3 px. Если кусок не узнан, точка ведётся от кадра к кадру, как раньше.

Точки ищутся заново только по запросу reset. Между сбросами точки, ушедшие за матрицу или потерянные Lucas-Kanade, не восполняются. Когда теряется последняя, client публикует пустой массив и ждёт следующего сброса.

Адаптер, output, ROI экрана, размер Gray8-матрицы и области HUD задаются в `vision-settings` (файл копируется рядом с exe).

**HUD:** надписи и кнопки симулятора стоят на месте, когда сцена движется. `hud_rect=x,y,ширина,высота` в px матрицы закрывает такую область вместе с полем в половину окна Lucas-Kanade: точки там не ищутся, а зашедшая туда точка теряется. Если меняется HUD, ROI или размер матрицы, области надо поправить.

Host при старте печатает список DXGI adapter/output; разрешение выбранного экрана берётся из системы.

## Структура

```
common/SharedFrame.hpp              контракт кадра, triple buffer IPC
common/SharedPoints.hpp             контракт массива точек, triple buffer IPC
common/TrackRequests.hpp            контракт запросов к client
common/VisionSettings.*             vision-settings
host/DxgiCaptureService.*           DXGI, shader, staging pool
host/SharedFrameWriter.*            публикация последнего кадра
host/preprocess.hlsl                downsample + Rec.709 grayscale
vision-settings                     adapter, output, ROI, матрица, области HUD
client/SharedFrameReader.*          чтение последнего кадра
client/SharedPointsWriter.*         публикация последнего массива точек
client/HudMask.*                    где нельзя брать точки
client/ReferencePatches.*           сверка точек с запомненной картинкой
client/TrackRequestsServer.*        запросы reset и anchor
client/FeatureTrackingService.*     Shi-Tomasi, Lucas-Kanade
film/main.cpp                       vision-film: запись кадров для проверки
scripts/                            toolchain и сборка
```

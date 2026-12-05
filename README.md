# vision

Минимальный стенд захвата экрана DXGI и трекинга Lucas–Kanade. `vision-host.exe` снимает DXGI output и ROI из `vision-settings`, уменьшает кадр на GPU до Gray8-матрицы из того же файла и публикует последний кадр в triple buffer `Local\VisionFrame`. `vision-client.exe` забирает последний кадр, ищет точки во внутреннем ROI матрицы и публикует последний массив в triple buffer `Local\VisionPoints`.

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

Результаты: `out\debug\vision-host.exe` и `out\debug\vision-client.exe`.

В Cursor задачи `Setup vision` и `Build vision` описаны в `.vscode` этого каталога. Сборка драйвера виртуального контроллера остаётся в каталоге `control`.

## Запуск

Сначала host, затем client. Остановка: Ctrl+C.

```powershell
.\out\debug\vision-host.exe
.\out\debug\vision-client.exe
```

Если mapping `Local\VisionFrame` ещё не создан, client сообщает об этом и завершается. Массив точек client публикует в `Local\VisionPoints.v4`. У каждой точки есть идентификатор, координаты и ошибка сопровождения Lucas-Kanade.

Точки ищутся заново только по запросу сброса трека (`TrackReset`, его шлёт calibrate). Между сбросами точки, ушедшие за матрицу или потерянные Lucas-Kanade, не восполняются. Когда теряется последняя, client публикует пустой массив и ждёт следующего сброса.

Адаптер, output, ROI экрана, размер Gray8-матрицы и внутренний ROI точек задаются в `vision-settings` (файл копируется рядом с exe). Host при старте печатает список DXGI adapter/output; разрешение выбранного экрана берётся из системы.

## Структура

```
common/SharedFrame.hpp              контракт кадра, triple buffer IPC
common/SharedPoints.hpp             контракт массива точек, triple buffer IPC
common/VisionSettings.*             vision-settings
host/DxgiCaptureService.*           DXGI, shader, staging pool
host/SharedFrameWriter.*            публикация последнего кадра
host/preprocess.hlsl                downsample + Rec.709 grayscale
vision-settings                     adapter, output, ROI, матрица, внутренний ROI
client/SharedFrameReader.*          чтение последнего кадра
client/SharedPointsWriter.*         публикация последнего массива точек
client/FeatureTrackingService.*     внутренний ROI, Shi-Tomasi, Lucas-Kanade
scripts/                            toolchain и сборка
```

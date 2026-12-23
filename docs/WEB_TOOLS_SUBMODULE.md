# Вынос `web-tools` в отдельный репозиторий (git submodule)

> **Актуальный статус:** субмодуль `web-tools` удалён из репозитория игрового сервера —
> утилиты не нужны серверу при сборке и работе. Разработка Editor Studio и прочих утилит
> ведётся в отдельном репозитории [Teeworlds-MRPG-0.6-Web](https://github.com/kurosio/Teeworlds-MRPG-0.6-Web) —
> это важная часть игры: именно Editor Studio и прочие утилиты используются для создания
> контента и обслуживания сервера. Текст ниже — история выноса и прежняя схема
> деплоя, для справки.

Цель: игровой сервер и сервер утилит обновляются независимо и одной командой.

| сервер | что крутится | обновление одной командой |
| --- | --- | --- |
| игровой | `deploy.sh`: сборка сервера/relay/testrunner (C++), тесты, systemd-юниты `mmoteeworlds-server`, `mmoteeworlds-relay`, replication guard с автозапуском | `sudo ./deploy.sh build release` (+ `sudo ./deploy.sh test`) |
| утилит | `web-tools/tools.sh`: все утилиты в Docker (Editor Studio, skins_api, Discord bridge, редактор переводов), юнит `mmoteeworlds-tools` с автозапуском | `sudo ./tools.sh update` (+ `sudo ./tools.sh test`) |

`tools.sh` специально лежит **внутри** `web-tools` и автономен: ему не нужен основной
репозиторий, `git`/`cmake` и тулчейн хоста — только Docker (+ systemd для автозапуска).
Поэтому один и тот же скрипт работает в трёх раскладках: подкаталог основного репозитория,
git submodule и standalone-клон на сервере утилит. `deploy.sh` утилитами больше не управляет,
а только делегирует в `web-tools/tools.sh` (`build`, `service install`, `service all`,
устаревший алиас `service tools <action>`), если скрипт присутствует и `UPDATE_TOOLS=1`.

Ниже — порядок действий по выносу. Всё можно сделать вручную; шаги 2–3 автоматизирует
`scripts/extract-web-tools-submodule.sh` (по умолчанию — dry-run, только печать команд).

## Шаг 1. Создать новый пустой репозиторий

На GitHub создать пустой репозиторий без README и лицензии, например
`kurosio/Teeworlds-MRPG-0.6-WebTools`. Дальше он обозначается как `<URL>`:

```text
https://github.com/kurosio/Teeworlds-MRPG-0.6-WebTools.git
```

## Шаг 2. Отделить историю `web-tools` в новый репозиторий

`git subtree split` переносит в новую ветку только историю подкаталога `web-tools`
(авторы и сообщения коммитов сохраняются; хеши новые — это нормально):

```bash
git checkout main            # актуальная ветка основного репозитория, дерево чистое
git subtree split --prefix=web-tools -b web-tools-split
git push <URL> web-tools-split:main
git branch -D web-tools-split
```

Проверка: клонировать `<URL>` в отдельный каталог — в корне должны быть `tools.sh`,
`docker-compose.yml`, `.env.example`, `DOCKER.md`, `editor-studio/`, `tools/`, а
`./tools.sh help` работает без основного репозитория рядом.

## Шаг 3. Заменить каталог сабмодулем в основном репозитории

```bash
git rm -r web-tools
git commit -m "Remove web-tools (moved to its own repository)"
rm -rf web-tools   # см. ниже: убрать оставшиеся игнорируемые файлы
git submodule add <URL> web-tools
git commit -m "Add web-tools as a submodule"
git push
```

`git submodule add` сам клонирует репозиторий в `web-tools/` и записывает `.gitmodules`.
Если забыть шаг 2 и сразу делать `submodule add` в непустой каталог, git ругнётся — каталог
должен быть удалён коммитом выше.

> **Важно про `rm -rf web-tools`.** `git rm` удаляет только отслеживаемые файлы.
> Игнорируемые (`__pycache__/`, `editor-studio/data/*.sqlite`, `node_modules/`, `.env`)
> остаются в каталоге, и `git submodule add` отказывается работать в непустом каталоге:
> `fatal: 'web-tools' already exists and is not a valid git repo`. Поэтому после коммита
> каталог нужно удалить целиком. Нужные runtime-данные (прежде всего
> `editor-studio/data/*.sqlite` и `db-sync-config.json` — их нет в git) предварительно
> скопировать в безопасное место.

## Шаг 4. Правила `.gitignore` (уже подготовлены заранее)

Ничего переносить вручную не нужно: правила, которые раньше лежали в корневом `.gitignore`
основного репозитория, уже перенесены в `web-tools/.gitignore` (пути — от корня `web-tools`):
runtime-данные Editor Studio (`editor-studio/data/db-dumps/`, `db-sync-config.json`,
`*.sqlite*`, `*.json` с исключением `db-config.example.json`, `*.db`), `data/db-dumps/`,
`editor-studio/node_modules/`, а также standalone-каталоги (`maps/*`, `server_lang/*`,
`data/mapres/*` — трекаются только `.gitkeep`) и `__pycache__/`. Из корневого `.gitignore`
основного репозитория эти строки убраны. Правила про `.env` и `tools/discord/bridge.cfg`
изначально лежали внутри `web-tools` и переезжают сами.

После выноса достаточно проверить в сабмодуле: `git status` не показывает runtime-файлы
(`*.sqlite`, `.env`, `bridge.cfg`, `__pycache__`) как untracked.

## Шаг 5. Проверить основной репозиторий

```bash
# свежий клон основного репозитория сразу с сабмодулем:
git clone --recurse-submodules <URL-основного-репо> mrpg && cd mrpg

./deploy.sh config                                   # TOOLS_SCRIPT=.../web-tools/tools.sh
./deploy.sh service tools doctor                     # алиас делегирует в tools.sh
sudo ./deploy.sh service install                     # сервер+relay+guard и делегирование tools install
sudo ./deploy.sh build release                       # pull + сборка C++ + делегирование tools.sh update
```

Если клонировать без `--recurse-submodules`, каталог `web-tools/` будет пустым:
`deploy.sh` предупредит и подскажет `git submodule update --init web-tools`
(при `git pull` через `deploy.sh build` сабмодуль подтягивается сам).

## Шаг 6. Настроить сервер утилит

```bash
git clone <URL> web-tools
cd web-tools
# в .env — каталоги именно этого сервера (дефолты ../maps и т.п. предполагают
# основной репозиторий рядом):
#   MAPS_DIR=/srv/mrpg/maps
#   MAPRES_DIR=/srv/mrpg/data/mapres
#   TRANSLATION_ROOT=/srv/mrpg/server_lang
#   EDITOR_DB_HOST=<хост игровой БД, доступный с этого сервера>
sudo ./tools.sh install     # .env, юнит + автозапуск, сборка образов, старт
sudo ./tools.sh doctor
```

Дальше обновления — одной командой: `sudo ./tools.sh update`
(`git pull` + пересборка образов + перезапуск), проверка — `sudo ./tools.sh test`.

## Рабочий процесс после выноса

Разработка утилит ведётся в репозитории `web-tools`, основного репозитория это не касается:

```bash
# в репозитории утилит:
git commit ... && git push

# на сервере утилит (или на игровом сервере — через deploy.sh):
sudo ./tools.sh update
```

Чтобы указатель сабмодуля в основном репозитории не отставал от кода, который уже крутится
на серверах, после пуша в репозиторий утилит обновить указатель и закоммитить в основной:

```bash
git submodule update --remote web-tools
git add web-tools
git commit -m "Bump web-tools"
git push
```

Нюансы:

- Чекаут сабмодуля в основном репозитории сидит на detached HEAD. `tools.sh update` это
  замечает и сам переключается на default-ветку сабмодуля перед `git pull`, поэтому на
  серверах утилиты обновляются до свежего коммита, даже если указатель ещё не бампнут.
  При следующем `deploy.sh build` сабмодуль вернётся к записанному указателю
  (`git submodule update --init web-tools` в `git_update`), а делегированный
  `tools.sh update` снова подтянет свежий — расхождение видно в `git status`, бамп
  указателя его закрывает.
- Локальные `.env`, `tools/discord/bridge.cfg`, `editor-studio/data/*.sqlite` не коммитятся
  (игнорируются внутри сабмодуля после шага 4) и не затираются `git pull`.
- Клонирование с локального пути (`git clone /path/to/repo`, в т.ч. тесты и зеркала)
  git по умолчанию запрещает для сабмодулей: нужен флаг
  `git -c protocol.file.allow=always clone --recurse-submodules ...`.
  Для https-URL GitHub это не требуется.
- Откат: `git revert` коммита «Add web-tools as a submodule» в основном репозитории
  возвращает каталог (история в новом репозитории при этом не теряется), либо просто
  откатить указатель сабмодуля на предыдущий коммит.

## Автоматизация шагов 2–3

```bash
scripts/extract-web-tools-submodule.sh <URL>                 # dry-run: только печать команд
scripts/extract-web-tools-submodule.sh <URL> --execute       # subtree split + push в <URL>
scripts/extract-web-tools-submodule.sh <URL> --execute --add-submodule
                                                             # + замена web-tools сабмодулем
                                                             #   (два коммита в основном репо)
```

Скрипт требует чистого дерева и ничего не пушит в основной репозиторий — пуш основного
репозитория и шаг 4 (`.gitignore`) остаются ручными.

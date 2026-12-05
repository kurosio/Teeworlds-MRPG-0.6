FROM php:8.2-apache

RUN apt-get update && apt-get install -y --no-install-recommends \
    default-mysql-client \
    openssh-client \
    zip \
    unzip \
    pkg-config \
    libsqlite3-dev \
    libpng-dev \
    zlib1g-dev \
    git \
    curl \
    && rm -rf /var/lib/apt/lists/*

# pdo_sqlite обязателен: настройки, гостевые аккаунты и запросы живут в
# data/editor-studio.sqlite (api/store.php). pdo_mysql — для игровой базы.
# gd — для серверного рендера PNG-скриншотов карт AI API / MCP (при отсутствии работает pure-PHP fallback).
RUN docker-php-ext-install -j"$(nproc)" mysqli pdo_mysql pdo_sqlite gd \
    && docker-php-ext-enable opcache \
    && { \
        echo 'opcache.enable=1'; \
        echo 'opcache.memory_consumption=128'; \
        echo 'opcache.interned_strings_buffer=16'; \
        echo 'opcache.max_accelerated_files=10000'; \
        echo 'opcache.revalidate_freq=2'; \
        echo 'opcache.validate_timestamps=1'; \
    } > /usr/local/etc/php/conf.d/opcache-recommended.ini

# proxy + proxy_http: обратный прокси /skins-api/ → сервис skins-api стека
# (docker/skins-api-proxy.conf, подключается из apache-config.conf через IncludeOptional).
RUN a2enmod rewrite headers deflate expires proxy proxy_http

WORKDIR /var/www/html

COPY . /var/www/html/

COPY apache-config.conf /etc/apache2/sites-available/editor-studio.conf

# Docker-часть конфига: обратный прокси skins_api (в обычной установке Apache файла нет,
# и IncludeOptional в apache-config.conf ничего не делает).
COPY docker/skins-api-proxy.conf /etc/apache2/conf-available/editor-studio-docker.conf

# Точка входа: uid/gid воркера, лимиты PHP, проверка прав на смонтированные каталоги
# и подготовка базы студии (editor-studio-init) при каждом старте контейнера.
RUN install -m 0755 /var/www/html/docker/entrypoint.sh /usr/local/bin/editor-studio-entrypoint \
    && install -m 0755 /var/www/html/docker/editor-studio-init /usr/local/bin/editor-studio-init \
    && rm -rf /var/www/html/docker

RUN a2dissite 000-default.conf && \
    a2ensite editor-studio.conf

RUN mkdir -p \
    /var/www/html/scenarios \
    /var/www/html/data/db-dumps \
    && chown -R www-data:www-data /var/www/html \
    && chmod -R 755 /var/www/html \
    && chmod -R 775 /var/www/html/scenarios \
    && chmod -R 775 /var/www/html/data

EXPOSE 80

ENTRYPOINT ["editor-studio-entrypoint"]

CMD ["apache2-foreground"]

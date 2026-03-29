<?php

return [
    'default' => env('CACHE_DRIVER', 'redis'),

    'stores' => [
        'file' => [
            'type' => 'File',
            'path' => '',
            'prefix' => '',
            'expire' => 0,
            'tag_prefix' => 'tag:',
            'serialize' => [],
        ],
        'redis' => [
            'type' => 'redis',
            'host' => env('REDIS_HOST', '127.0.0.1'),
            'port' => env('REDIS_PORT', 6379),
            'password' => env('REDIS_PASSWORD', ''),
            'select' => env('REDIS_SELECT', 0),
            'timeout' => env('REDIS_TIMEOUT', 0),
            'expire' => env('REDIS_EXPIRE', 0),
            'prefix' => env('REDIS_PREFIX', 'ridespec:'),
        ],
    ],
];

<?php

use app\controller\Api\DemoController;
use think\facade\Route;

Route::get('think', function () {
    return 'hello,ThinkPHP8!';
});

Route::get('/', [DemoController::class, 'index']);
Route::get('api/health', [DemoController::class, 'health']);
Route::get('api/home', [DemoController::class, 'home']);
Route::get('api/configurator', [DemoController::class, 'configurator']);
Route::get('api/garage', [DemoController::class, 'garage']);
Route::get('api/orders', [DemoController::class, 'orders']);
Route::get('api/profile', [DemoController::class, 'profile']);

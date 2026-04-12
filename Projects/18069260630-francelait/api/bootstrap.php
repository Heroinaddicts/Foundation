<?php

declare(strict_types=1);

function app_config(): array
{
    static $config;

    if ($config === null) {
        $config = require __DIR__ . '/config.php';
    }

    return $config;
}

function storage_path(string $file): string
{
    return dirname(__DIR__) . DIRECTORY_SEPARATOR . 'storage' . DIRECTORY_SEPARATOR . $file;
}

function json_response(array $payload, int $status = 200): void
{
    http_response_code($status);
    header('Content-Type: application/json; charset=utf-8');
    echo json_encode($payload, JSON_PRETTY_PRINT | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
    exit;
}

function request_payload(): array
{
    $raw = file_get_contents('php://input');
    if (!$raw) {
        return $_POST ?: [];
    }

    $decoded = json_decode($raw, true);
    return is_array($decoded) ? $decoded : [];
}

function initial_state(): array
{
    $prizes = [];

    foreach (app_config()['prizes'] as $prize) {
        $prizes[$prize['id']] = [
            'remaining' => $prize['stock'],
            'claimed' => 0,
        ];
    }

    return [
        'prizes' => $prizes,
        'spins' => [],
        'last_reset_at' => gmdate(DATE_ATOM),
    ];
}

function load_state_unlocked(): array
{
    $path = storage_path('state.json');
    if (!file_exists($path)) {
        $state = initial_state();
        file_put_contents($path, encode_state($state));
        return $state;
    }

    $raw = file_get_contents($path);
    $decoded = json_decode($raw ?: '', true);

    if (!is_array($decoded) || !isset($decoded['prizes'], $decoded['spins'])) {
        $state = initial_state();
        file_put_contents($path, encode_state($state));
        return $state;
    }

    return sync_state_prizes($decoded);
}

function sync_state_prizes(array $state): array
{
    if (!isset($state['prizes']) || !is_array($state['prizes'])) {
        $state['prizes'] = [];
    }

    foreach (app_config()['prizes'] as $prize) {
        $prizeId = $prize['id'];
        $current = $state['prizes'][$prizeId] ?? null;

        if (!is_array($current)) {
            $state['prizes'][$prizeId] = [
                'remaining' => $prize['stock'],
                'claimed' => 0,
            ];
            continue;
        }

        if (!array_key_exists('remaining', $current)) {
            $state['prizes'][$prizeId]['remaining'] = $prize['stock'];
        }

        if (!array_key_exists('claimed', $current)) {
            $state['prizes'][$prizeId]['claimed'] = 0;
        }
    }

    return $state;
}

function encode_state(array $state): string
{
    return json_encode($state, JSON_PRETTY_PRINT | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
}

function with_state(callable $callback)
{
    $lockPath = storage_path('state.lock');
    $statePath = storage_path('state.json');

    if (!file_exists($lockPath)) {
        touch($lockPath);
    }

    $lockHandle = fopen($lockPath, 'c+');
    if (!$lockHandle) {
        json_response(['ok' => false, 'message' => 'Impossible d ouvrir le verrou local.'], 500);
    }

    try {
        if (!flock($lockHandle, LOCK_EX)) {
            json_response(['ok' => false, 'message' => 'Impossible de verrouiller le stockage local.'], 500);
        }

        $state = load_state_unlocked();
        $result = $callback($state);

        if (is_array($result) && array_key_exists('state', $result)) {
            file_put_contents($statePath, encode_state($result['state']));
        }

        flock($lockHandle, LOCK_UN);
        fclose($lockHandle);

        return $result;
    } catch (Throwable $exception) {
        flock($lockHandle, LOCK_UN);
        fclose($lockHandle);
        json_response([
            'ok' => false,
            'message' => 'Erreur interne.',
            'detail' => $exception->getMessage(),
        ], 500);
    }
}

function choose_prize(array $state): array
{
    $weighted = [];
    $totalWeight = 0;

    foreach (app_config()['prizes'] as $index => $prize) {
        $remaining = $state['prizes'][$prize['id']]['remaining'] ?? $prize['stock'];
        if ($remaining !== null && $remaining <= 0) {
            continue;
        }

        $weighted[] = [
            'config' => $prize,
            'index' => $index,
        ];
        $totalWeight += max(1, (int) $prize['weight']);
    }

    if ($weighted === [] || $totalWeight <= 0) {
        throw new RuntimeException('Aucun lot disponible.');
    }

    $pick = random_int(1, $totalWeight);
    $cursor = 0;

    foreach ($weighted as $entry) {
        $cursor += max(1, (int) $entry['config']['weight']);
        if ($pick <= $cursor) {
            return $entry;
        }
    }

    return $weighted[array_key_last($weighted)];
}

function issue_claim_code(): string
{
    $alphabet = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789';
    $token = '';

    for ($index = 0; $index < 6; $index++) {
        $token .= $alphabet[random_int(0, strlen($alphabet) - 1)];
    }

    return 'SF-' . date('md') . '-' . $token;
}

function client_ip(): string
{
    return $_SERVER['REMOTE_ADDR'] ?? '0.0.0.0';
}

function today_iso(): string
{
    return gmdate('Y-m-d');
}

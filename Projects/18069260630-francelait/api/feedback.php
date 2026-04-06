<?php

declare(strict_types=1);

require __DIR__ . '/bootstrap.php';

$payload = request_payload();
$playerId = trim((string) ($payload['playerId'] ?? ''));
$playerId = $playerId !== '' ? preg_replace('/[^a-zA-Z0-9_-]/', '', $playerId) : 'anonymous';
$rating = (int) ($payload['rating'] ?? 0);
$message = trim((string) ($payload['message'] ?? ''));
$userAgent = trim((string) ($_SERVER['HTTP_USER_AGENT'] ?? ''));

if ($rating < 1 || $rating > 4) {
    json_response([
        'ok' => false,
        'message' => 'La note doit etre comprise entre 1 et 4.',
    ], 422);
}

$entry = [
    'playerId' => $playerId,
    'rating' => $rating,
    'message' => $message,
    'createdAt' => gmdate(DATE_ATOM),
    'ip' => client_ip(),
    'userAgent' => substr($userAgent, 0, 300),
];

$path = storage_path('feedback.ndjson');
$handle = fopen($path, 'ab');

if (!$handle) {
    json_response([
        'ok' => false,
        'message' => 'Impossible d enregistrer l avis.',
    ], 500);
}

try {
    if (!flock($handle, LOCK_EX)) {
        throw new RuntimeException('lock_failed');
    }

    fwrite($handle, json_encode($entry, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) . PHP_EOL);
    fflush($handle);
    flock($handle, LOCK_UN);
    fclose($handle);
} catch (Throwable $exception) {
    flock($handle, LOCK_UN);
    fclose($handle);

    json_response([
        'ok' => false,
        'message' => 'Impossible d enregistrer l avis.',
        'detail' => $exception->getMessage(),
    ], 500);
}

json_response([
    'ok' => true,
    'message' => 'Avis enregistre.',
]);

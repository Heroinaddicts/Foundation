<?php

declare(strict_types=1);

require __DIR__ . '/bootstrap.php';

$config = app_config();
$payload = request_payload();
$playerId = trim((string) ($payload['playerId'] ?? ''));
$playerId = $playerId !== '' ? preg_replace('/[^a-zA-Z0-9_-]/', '', $playerId) : '';

if ($playerId === '') {
    json_response([
        'ok' => false,
        'message' => 'Session de demonstration invalide. Rechargez la page.',
    ], 422);
}

$result = with_state(function (array $state) use ($config, $playerId): array {
    $today = today_iso();

    if (!$config['activity']['demo_mode']) {
        foreach ($state['spins'] as $spin) {
            if (($spin['playerId'] ?? '') === $playerId && ($spin['date'] ?? '') === $today) {
                return [
                    'state' => $state,
                    'response' => [
                        'ok' => false,
                        'message' => 'Une participation a deja ete enregistree aujourd hui pour cette session.',
                    ],
                    'status' => 429,
                ];
            }
        }
    }

    $chosen = choose_prize($state);
    $prize = $chosen['config'];
    $prizeId = $prize['id'];

    if ($state['prizes'][$prizeId]['remaining'] !== null) {
        $state['prizes'][$prizeId]['remaining']--;
    }
    $state['prizes'][$prizeId]['claimed']++;

    $code = issue_claim_code();
    $state['spins'][] = [
        'playerId' => $playerId,
        'prizeId' => $prizeId,
        'label' => $prize['label'],
        'code' => $code,
        'date' => $today,
        'createdAt' => gmdate(DATE_ATOM),
        'ip' => client_ip(),
    ];

    if (count($state['spins']) > 300) {
        $state['spins'] = array_slice($state['spins'], -300);
    }

    return [
        'state' => $state,
        'response' => [
            'ok' => true,
            'message' => 'La roue est prete.',
            'prize' => [
                'id' => $prizeId,
                'label' => $prize['label'],
                'short' => $prize['short'],
                'description' => $prize['description'],
                'color' => $prize['color'],
                'index' => $chosen['index'],
                'remaining' => $state['prizes'][$prizeId]['remaining'],
            ],
            'claimCode' => $code,
            'demoMode' => (bool) $config['activity']['demo_mode'],
        ],
        'status' => 200,
    ];
});

json_response($result['response'], $result['status']);

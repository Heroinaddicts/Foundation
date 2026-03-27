<?php

declare(strict_types=1);

require __DIR__ . '/bootstrap.php';

if (!app_config()['activity']['demo_mode']) {
    json_response([
        'ok' => false,
        'message' => 'La reinitialisation est desactivee hors mode demonstration.',
    ], 403);
}

$result = with_state(function (): array {
    $state = initial_state();

    return [
        'state' => $state,
        'response' => [
            'ok' => true,
            'message' => 'La demo locale a ete reinitialisee.',
            'stateSummary' => [
                'lastResetAt' => $state['last_reset_at'],
            ],
        ],
        'status' => 200,
    ];
});

json_response($result['response'], $result['status']);

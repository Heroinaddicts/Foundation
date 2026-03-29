<?php

namespace app\controller\Api;

use app\BaseController;
use app\service\DemoPayloadService;

class DemoController extends BaseController
{
    protected DemoPayloadService $payloadService;

    public function __construct()
    {
        $this->payloadService = new DemoPayloadService();
    }

    public function health()
    {
        return json($this->payloadService->health());
    }

    public function index()
    {
        return json($this->payloadService->index());
    }

    public function home()
    {
        return json($this->payloadService->home());
    }

    public function configurator()
    {
        return json($this->payloadService->configurator());
    }

    public function garage()
    {
        return json($this->payloadService->garage());
    }

    public function orders()
    {
        return json($this->payloadService->orders());
    }

    public function profile()
    {
        return json($this->payloadService->profile());
    }
}

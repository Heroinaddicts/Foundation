<?php

namespace app\service;

class DemoPayloadService
{
    public function index(): array
    {
        return [
            'app' => 'RideSpec API',
            'message' => '这是项目接口服务，不是后台页面。',
            'available_routes' => [
                '/api/health',
                '/api/home',
                '/api/configurator',
                '/api/garage',
                '/api/orders',
                '/api/profile',
            ],
        ];
    }

    public function health(): array
    {
        return [
            'app' => 'RideSpec API',
            'framework' => 'ThinkPHP 8',
            'database' => [
                'driver' => env('DB_TYPE', 'mysql'),
                'host' => env('DB_HOST', '127.0.0.1'),
                'database' => env('DB_NAME', 'ridespec'),
            ],
            'cache' => [
                'driver' => env('CACHE_DRIVER', 'redis'),
                'host' => env('REDIS_HOST', '127.0.0.1'),
                'port' => env('REDIS_PORT', '6379'),
            ],
            'timestamp' => date('c'),
        ];
    }

    public function home(): array
    {
        return [
            'banners' => [
                [
                    'id' => 'launch',
                    'eyebrow' => '首版体验',
                    'title' => '公路车配置 App',
                    'subtitle' => '把车架、套件、轮组、颜色和涂装放到同一个操作流里。',
                    'cta' => '开始配置',
                    'startColorValue' => 0xFF101727,
                    'endColorValue' => 0xFF31415F,
                ],
                [
                    'id' => 'paint',
                    'eyebrow' => '涂装工坊',
                    'title' => '配置与涂装一体化',
                    'subtitle' => '首版先打通配色预览、壁纸入口和车库保存的基础闭环。',
                    'cta' => '查看首版能力',
                    'startColorValue' => 0xFF2C2A67,
                    'endColorValue' => 0xFF6E5BF6,
                ],
            ],
            'featured_bikes' => [
                [
                    'id' => 'sl8',
                    'brand' => 'Specialized',
                    'model' => 'S-Works SL8',
                    'tag' => '竞赛旗舰',
                    'story' => '偏进攻的空气动力学公路平台，适合做高端定制展示。',
                    'priceLabel' => '¥59,999 起',
                    'primaryColorValue' => 0xFF1E263C,
                    'accentColorValue' => 0xFFF97316,
                ],
                [
                    'id' => 'dogma',
                    'brand' => 'Pinarello',
                    'model' => 'Dogma F',
                    'tag' => '高端整车',
                    'story' => '适合展示高端轮组、套件和品牌涂装的组合空间。',
                    'priceLabel' => '¥62,800 起',
                    'primaryColorValue' => 0xFF111827,
                    'accentColorValue' => 0xFF38BDF8,
                ],
                [
                    'id' => 'madone',
                    'brand' => 'Trek',
                    'model' => 'Madone SLR',
                    'tag' => '品牌门面',
                    'story' => '适合首页推荐和主题海报，用来承接营销活动位。',
                    'priceLabel' => '¥55,600 起',
                    'primaryColorValue' => 0xFF1F2937,
                    'accentColorValue' => 0xFF8B5CF6,
                ],
            ],
            'highlight_metrics' => [
                '3 个主流程页面',
                '18 个可切换配件选项',
                '5 个核心业务模块',
            ],
        ];
    }

    public function configurator(): array
    {
        return [
            'base_model_name' => 'RideSpec Demo Platform',
            'base_subtitle' => '首版优先展示公路车配置、预览、保存和订单流。',
            'base_price' => 48999,
            'base_weight' => 7350,
            'categories' => [
                [
                    'id' => 'frame',
                    'label' => '车架平台',
                    'shortLabel' => '车架',
                    'caption' => '决定风格、几何和基础视觉。',
                ],
                [
                    'id' => 'wheelset',
                    'label' => '轮组',
                    'shortLabel' => '轮组',
                    'caption' => '控制滚动感、竞赛感与视觉冲击。',
                ],
                [
                    'id' => 'groupset',
                    'label' => '传动套件',
                    'shortLabel' => '套件',
                    'caption' => '决定性能主线，也是配置器的核心卡位之一。',
                ],
                [
                    'id' => 'saddle',
                    'label' => '坐垫',
                    'shortLabel' => '坐垫',
                    'caption' => '提升轻量化和个性化体验。',
                ],
                [
                    'id' => 'cockpit',
                    'label' => '把组',
                    'shortLabel' => '把组',
                    'caption' => '控制一体把风格和整车前脸。',
                ],
                [
                    'id' => 'paint',
                    'label' => '涂装方案',
                    'shortLabel' => '涂装',
                    'caption' => '决定整车情绪与品牌感。',
                ],
            ],
            'options_by_category' => [
                'frame' => [
                    [
                        'id' => 'frame-sl8',
                        'categoryId' => 'frame',
                        'title' => 'S-Works SL8',
                        'subtitle' => '空气竞赛型',
                        'description' => '偏竞赛路线的公路旗舰平台，适合首版高端展示。',
                        'tag' => '主推',
                        'priceDelta' => 0,
                        'weightDelta' => 0,
                        'primaryColorValue' => 0xFF172033,
                        'accentColorValue' => 0xFFF97316,
                    ],
                    [
                        'id' => 'frame-dogma',
                        'categoryId' => 'frame',
                        'title' => 'Dogma F',
                        'subtitle' => '均衡高端型',
                        'description' => '品牌辨识度高，适合承接品牌定制展示。',
                        'tag' => '高端',
                        'priceDelta' => 3800,
                        'weightDelta' => 110,
                        'primaryColorValue' => 0xFF111827,
                        'accentColorValue' => 0xFF38BDF8,
                    ],
                ],
                'wheelset' => [
                    [
                        'id' => 'wheel-roval',
                        'categoryId' => 'wheelset',
                        'title' => 'Roval Rapide CLX',
                        'subtitle' => '深框竞赛',
                        'description' => '深框视觉最强，适合作为演示主轮组。',
                        'tag' => '竞技',
                        'priceDelta' => 0,
                        'weightDelta' => -120,
                        'primaryColorValue' => 0xFF0F172A,
                        'accentColorValue' => 0xFFF59E0B,
                    ],
                    [
                        'id' => 'wheel-bora',
                        'categoryId' => 'wheelset',
                        'title' => 'Bora Ultra WTO',
                        'subtitle' => '高速巡航',
                        'description' => '高速度感和高客单价展示兼顾。',
                        'tag' => '旗舰',
                        'priceDelta' => 4600,
                        'weightDelta' => -180,
                        'primaryColorValue' => 0xFF1E293B,
                        'accentColorValue' => 0xFF22C55E,
                    ],
                ],
                'groupset' => [
                    [
                        'id' => 'group-dura',
                        'categoryId' => 'groupset',
                        'title' => 'Dura-Ace Di2',
                        'subtitle' => '电子变速',
                        'description' => '高端电子套件，适合首版展示性能层级。',
                        'tag' => '高频',
                        'priceDelta' => 0,
                        'weightDelta' => 0,
                        'primaryColorValue' => 0xFF111827,
                        'accentColorValue' => 0xFFE5E7EB,
                    ],
                    [
                        'id' => 'group-red',
                        'categoryId' => 'groupset',
                        'title' => 'SRAM Red AXS',
                        'subtitle' => '无线套件',
                        'description' => '更激进的科技感路线，适合亮色涂装。',
                        'tag' => '科技',
                        'priceDelta' => 5200,
                        'weightDelta' => -140,
                        'primaryColorValue' => 0xFF111827,
                        'accentColorValue' => 0xFFEF4444,
                    ],
                ],
                'saddle' => [
                    [
                        'id' => 'saddle-sworks',
                        'categoryId' => 'saddle',
                        'title' => 'S-Works Power',
                        'subtitle' => '短鼻坐垫',
                        'description' => '首版默认轻量化坐垫方案。',
                        'tag' => '默认',
                        'priceDelta' => 0,
                        'weightDelta' => -45,
                        'primaryColorValue' => 0xFF111827,
                        'accentColorValue' => 0xFF94A3B8,
                    ],
                    [
                        'id' => 'saddle-fizik',
                        'categoryId' => 'saddle',
                        'title' => 'Fizik Argo Adaptive',
                        'subtitle' => '舒适性能',
                        'description' => '适合做材质质感和舒适路线展示。',
                        'tag' => '舒适',
                        'priceDelta' => 980,
                        'weightDelta' => 20,
                        'primaryColorValue' => 0xFF1E293B,
                        'accentColorValue' => 0xFF60A5FA,
                    ],
                ],
                'cockpit' => [
                    [
                        'id' => 'cockpit-integrated',
                        'categoryId' => 'cockpit',
                        'title' => '一体把 Aero Cockpit',
                        'subtitle' => '空气动力一体化',
                        'description' => '一体把是当前版本最直观的高端视觉入口。',
                        'tag' => '主推',
                        'priceDelta' => 0,
                        'weightDelta' => -95,
                        'primaryColorValue' => 0xFF0F172A,
                        'accentColorValue' => 0xFFCBD5E1,
                    ],
                    [
                        'id' => 'cockpit-classic',
                        'categoryId' => 'cockpit',
                        'title' => '经典弯把 + 把立',
                        'subtitle' => '改装空间更强',
                        'description' => '适合突出后续把带和配件扩展能力。',
                        'tag' => '自由',
                        'priceDelta' => -600,
                        'weightDelta' => 90,
                        'primaryColorValue' => 0xFF334155,
                        'accentColorValue' => 0xFFF59E0B,
                    ],
                ],
                'paint' => [
                    [
                        'id' => 'paint-shadow',
                        'categoryId' => 'paint',
                        'title' => '曜石黑橙',
                        'subtitle' => '品牌主推配色',
                        'description' => '适合首版展示品牌感和高端质感。',
                        'tag' => '首发',
                        'priceDelta' => 0,
                        'weightDelta' => 0,
                        'primaryColorValue' => 0xFF192235,
                        'accentColorValue' => 0xFFF97316,
                    ],
                    [
                        'id' => 'paint-ice',
                        'categoryId' => 'paint',
                        'title' => '冰川银蓝',
                        'subtitle' => '科技冷调',
                        'description' => '适合强调科技感和速度感。',
                        'tag' => '冷调',
                        'priceDelta' => 1800,
                        'weightDelta' => 0,
                        'primaryColorValue' => 0xFFDBEAFE,
                        'accentColorValue' => 0xFF2563EB,
                    ],
                ],
            ],
        ];
    }

    public function garage(): array
    {
        return [
            [
                'id' => 'garage-01',
                'title' => 'S-Works SL8 · 赛道版',
                'subtitle' => '曜石黑橙 / Roval Rapide CLX',
                'priceLabel' => '¥54899',
                'weightLabel' => '7090 g',
                'highlight' => 'Dura-Ace Di2',
                'accentColorValue' => 0xFFF97316,
                'tags' => ['主推', '竞赛', '高端'],
                'savedAtLabel' => '昨天 21:30',
            ],
            [
                'id' => 'garage-02',
                'title' => 'Dogma F · 科技版',
                'subtitle' => '冰川银蓝 / Bora Ultra WTO',
                'priceLabel' => '¥62799',
                'weightLabel' => '7010 g',
                'highlight' => 'SRAM Red AXS',
                'accentColorValue' => 0xFF2563EB,
                'tags' => ['科技', '展示', '海报'],
                'savedAtLabel' => '03-27 14:20',
            ],
        ];
    }

    public function orders(): array
    {
        return [
            [
                'id' => 'RS24032901',
                'title' => 'SL8 定制方案订单',
                'status' => '已支付，待装配',
                'detail' => '管理员已接收配置方案，正在准备轮组与把组装配。',
                'progress' => 0.42,
                'accentColorValue' => 0xFFF97316,
                'nextAction' => '预计 3 天内进入发货阶段',
            ],
            [
                'id' => 'RS24032207',
                'title' => '品牌联名壁纸包',
                'status' => '已完成',
                'detail' => '壁纸素材与定制海报已生成，可在车库中查看。',
                'progress' => 1.0,
                'accentColorValue' => 0xFF22C55E,
                'nextAction' => '支持再次导出或分享到社交平台',
            ],
        ];
    }

    public function profile(): array
    {
        return [
            'display_name' => 'Max / 首版演示账号',
            'tier_name' => 'Pro Builder',
            'member_code' => 'RS-2026-ALPHA',
            'upload_quota' => '8 / 月',
            'export_quota' => '20 / 月',
            'saved_build_count' => '2 个',
            'focus' => '首版重点：配置器、车库、订单、涂装入口。',
        ];
    }
}

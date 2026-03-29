import 'dart:async';

import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Core/Api/ridespec_api_interface.dart';

class MockRideSpecApi implements RideSpecApiInterface {
  @override
  Future<HomeFeed> fetchHomeFeed() async {
    await Future<void>.delayed(const Duration(milliseconds: 250));
    return HomeFeed(
      banners: const [
        HeroBannerModel(
          id: 'launch',
          eyebrow: '首版体验',
          title: '公路车配置 App',
          subtitle: '把车架、套件、轮组、颜色和涂装放到同一个操作流里。',
          cta: '开始配置',
          startColorValue: 0xFF101727,
          endColorValue: 0xFF31415F,
        ),
        HeroBannerModel(
          id: 'paint',
          eyebrow: '涂装工坊',
          title: '配置与涂装一体化',
          subtitle: '本版先打通配色预览、壁纸入口和车库保存的基础闭环。',
          cta: '查看首版能力',
          startColorValue: 0xFF2C2A67,
          endColorValue: 0xFF6E5BF6,
        ),
      ],
      featuredBikes: const [
        FeaturedBike(
          id: 'sl8',
          brand: 'Specialized',
          model: 'S-Works SL8',
          tag: '竞赛旗舰',
          story: '偏进攻的空气动力学公路平台，适合做高端定制展示。',
          priceLabel: '¥59,999 起',
          primaryColorValue: 0xFF1E263C,
          accentColorValue: 0xFFF97316,
        ),
        FeaturedBike(
          id: 'dogma',
          brand: 'Pinarello',
          model: 'Dogma F',
          tag: '高端整车',
          story: '适合展示高端轮组、套件和品牌涂装的组合空间。',
          priceLabel: '¥62,800 起',
          primaryColorValue: 0xFF111827,
          accentColorValue: 0xFF38BDF8,
        ),
        FeaturedBike(
          id: 'madone',
          brand: 'Trek',
          model: 'Madone SLR',
          tag: '品牌门面',
          story: '适合首页推荐和主题海报，用来承接营销活动位。',
          priceLabel: '¥55,600 起',
          primaryColorValue: 0xFF1F2937,
          accentColorValue: 0xFF8B5CF6,
        ),
      ],
      highlightMetrics: const ['3 个主流程页面', '18 个可切换配件选项', '5 个核心业务模块'],
    );
  }

  @override
  Future<ConfiguratorBootstrap> fetchConfigurator() async {
    await Future<void>.delayed(const Duration(milliseconds: 300));
    const categories = [
      AccessoryCategory(
        id: 'frame',
        label: '车架平台',
        shortLabel: '车架',
        caption: '决定风格、几何和基础视觉。',
      ),
      AccessoryCategory(
        id: 'wheelset',
        label: '轮组',
        shortLabel: '轮组',
        caption: '控制滚动感、竞赛感与视觉冲击。',
      ),
      AccessoryCategory(
        id: 'groupset',
        label: '传动套件',
        shortLabel: '套件',
        caption: '决定性能主线，也是配置器的核心卡位之一。',
      ),
      AccessoryCategory(
        id: 'saddle',
        label: '坐垫',
        shortLabel: '坐垫',
        caption: '提升轻量化和个性化体验。',
      ),
      AccessoryCategory(
        id: 'cockpit',
        label: '把组',
        shortLabel: '把组',
        caption: '控制一体把风格和整车前脸。',
      ),
      AccessoryCategory(
        id: 'paint',
        label: '涂装方案',
        shortLabel: '涂装',
        caption: '决定整车情绪与品牌感。',
      ),
    ];

    const options = <String, List<AccessoryOption>>{
      'frame': [
        AccessoryOption(
          id: 'frame-sl8',
          categoryId: 'frame',
          title: 'S-Works SL8',
          subtitle: '空气竞赛型',
          description: '偏竞赛路线的公路旗舰平台，适合做高端版本展示。',
          tag: '主推',
          priceDelta: 0,
          weightDelta: 0,
          primaryColorValue: 0xFF172033,
          accentColorValue: 0xFFF97316,
        ),
        AccessoryOption(
          id: 'frame-dogma',
          categoryId: 'frame',
          title: 'Dogma F',
          subtitle: '均衡高端型',
          description: '品牌辨识度高，适合承接高端品牌定制展示。',
          tag: '高端',
          priceDelta: 3800,
          weightDelta: 110,
          primaryColorValue: 0xFF111827,
          accentColorValue: 0xFF38BDF8,
        ),
        AccessoryOption(
          id: 'frame-madone',
          categoryId: 'frame',
          title: 'Madone SLR',
          subtitle: '营销展示型',
          description: '适合做首页活动车型与视觉海报联动。',
          tag: '推荐',
          priceDelta: 2500,
          weightDelta: 60,
          primaryColorValue: 0xFF1F2937,
          accentColorValue: 0xFF8B5CF6,
        ),
      ],
      'wheelset': [
        AccessoryOption(
          id: 'wheel-roval',
          categoryId: 'wheelset',
          title: 'Roval Rapide CLX',
          subtitle: '深框竞赛',
          description: '深框视觉最强，适合作为演示主轮组。',
          tag: '竞技',
          priceDelta: 0,
          weightDelta: -120,
          primaryColorValue: 0xFF0F172A,
          accentColorValue: 0xFFF59E0B,
        ),
        AccessoryOption(
          id: 'wheel-bora',
          categoryId: 'wheelset',
          title: 'Bora Ultra WTO',
          subtitle: '高速巡航',
          description: '高速、品牌感强，适合高客单价展示。',
          tag: '旗舰',
          priceDelta: 4600,
          weightDelta: -180,
          primaryColorValue: 0xFF1E293B,
          accentColorValue: 0xFF22C55E,
        ),
        AccessoryOption(
          id: 'wheel-aeolus',
          categoryId: 'wheelset',
          title: 'Aeolus RSL',
          subtitle: '平衡进攻',
          description: '更均衡的轮组方案，适合做默认配置。',
          tag: '均衡',
          priceDelta: 1800,
          weightDelta: -90,
          primaryColorValue: 0xFF334155,
          accentColorValue: 0xFF3B82F6,
        ),
      ],
      'groupset': [
        AccessoryOption(
          id: 'group-dura',
          categoryId: 'groupset',
          title: 'Dura-Ace Di2',
          subtitle: '电子变速',
          description: '适合首版演示高端电子套件的视觉和价格层级。',
          tag: '高频',
          priceDelta: 0,
          weightDelta: 0,
          primaryColorValue: 0xFF111827,
          accentColorValue: 0xFFE5E7EB,
        ),
        AccessoryOption(
          id: 'group-red',
          categoryId: 'groupset',
          title: 'SRAM Red AXS',
          subtitle: '无线套件',
          description: '更激进的科技感路线，适合搭配亮色涂装。',
          tag: '科技',
          priceDelta: 5200,
          weightDelta: -140,
          primaryColorValue: 0xFF111827,
          accentColorValue: 0xFFEF4444,
        ),
        AccessoryOption(
          id: 'group-super',
          categoryId: 'groupset',
          title: 'Campagnolo Super Record',
          subtitle: '意式风格',
          description: '强调品牌调性，适合品牌展示场景。',
          tag: '调性',
          priceDelta: 6100,
          weightDelta: -70,
          primaryColorValue: 0xFF1F2937,
          accentColorValue: 0xFF10B981,
        ),
      ],
      'saddle': [
        AccessoryOption(
          id: 'saddle-sworks',
          categoryId: 'saddle',
          title: 'S-Works Power',
          subtitle: '短鼻坐垫',
          description: '首版默认轻量化坐垫方案。',
          tag: '默认',
          priceDelta: 0,
          weightDelta: -45,
          primaryColorValue: 0xFF111827,
          accentColorValue: 0xFF94A3B8,
        ),
        AccessoryOption(
          id: 'saddle-fizik',
          categoryId: 'saddle',
          title: 'Fizik Argo Adaptive',
          subtitle: '舒适性能',
          description: '适合做材质质感和舒适路线展示。',
          tag: '舒适',
          priceDelta: 980,
          weightDelta: 20,
          primaryColorValue: 0xFF1E293B,
          accentColorValue: 0xFF60A5FA,
        ),
        AccessoryOption(
          id: 'saddle-selle',
          categoryId: 'saddle',
          title: 'Selle Italia SLR',
          subtitle: '经典竞赛',
          description: '更激进的外形，适合竞赛感车型。',
          tag: '轻量',
          priceDelta: 1400,
          weightDelta: -30,
          primaryColorValue: 0xFF111827,
          accentColorValue: 0xFFFB7185,
        ),
      ],
      'cockpit': [
        AccessoryOption(
          id: 'cockpit-integrated',
          categoryId: 'cockpit',
          title: '一体把 Aero Cockpit',
          subtitle: '空气动力一体化',
          description: '当前版本展示一体把是最直观的高端视觉入口。',
          tag: '主推',
          priceDelta: 0,
          weightDelta: -95,
          primaryColorValue: 0xFF0F172A,
          accentColorValue: 0xFFCBD5E1,
        ),
        AccessoryOption(
          id: 'cockpit-carbon',
          categoryId: 'cockpit',
          title: '超轻碳纤把组',
          subtitle: '轻量爬坡风格',
          description: '更轻的操控方案，适合做轻量化路线。',
          tag: '轻量',
          priceDelta: 1200,
          weightDelta: -150,
          primaryColorValue: 0xFF1E293B,
          accentColorValue: 0xFF22C55E,
        ),
        AccessoryOption(
          id: 'cockpit-classic',
          categoryId: 'cockpit',
          title: '经典弯把 + 把立',
          subtitle: '改装空间更强',
          description: '适合突出更换把带与自定义配件能力。',
          tag: '自由',
          priceDelta: -600,
          weightDelta: 90,
          primaryColorValue: 0xFF334155,
          accentColorValue: 0xFFF59E0B,
        ),
      ],
      'paint': [
        AccessoryOption(
          id: 'paint-shadow',
          categoryId: 'paint',
          title: '曜石黑橙',
          subtitle: '品牌主推配色',
          description: '适合首版展示品牌感和高端质感。',
          tag: '首发',
          priceDelta: 0,
          weightDelta: 0,
          primaryColorValue: 0xFF192235,
          accentColorValue: 0xFFF97316,
        ),
        AccessoryOption(
          id: 'paint-ice',
          categoryId: 'paint',
          title: '冰川银蓝',
          subtitle: '科技冷调',
          description: '适合强调科技感和速度感。',
          tag: '冷调',
          priceDelta: 1800,
          weightDelta: 0,
          primaryColorValue: 0xFFDBEAFE,
          accentColorValue: 0xFF2563EB,
        ),
        AccessoryOption(
          id: 'paint-race',
          categoryId: 'paint',
          title: '极昼白红',
          subtitle: '竞赛冲击',
          description: '适合活动版、联名版和营销页。',
          tag: '冲击',
          priceDelta: 2200,
          weightDelta: 0,
          primaryColorValue: 0xFFF8FAFC,
          accentColorValue: 0xFFEF4444,
        ),
      ],
    };

    return const ConfiguratorBootstrap(
      baseModelName: 'RideSpec Demo Platform',
      baseSubtitle: '首版优先展示公路车配置、预览、保存和订单流。',
      basePrice: 48999,
      baseWeight: 7350,
      categories: categories,
      optionsByCategory: options,
    );
  }

  @override
  Future<List<GarageBuild>> fetchGarageBuilds() async {
    await Future<void>.delayed(const Duration(milliseconds: 200));
    return const [
      GarageBuild(
        id: 'garage-01',
        title: 'S-Works SL8 · 赛道版',
        subtitle: '曜石黑橙 / Roval Rapide CLX',
        priceLabel: '¥54899',
        weightLabel: '7090 g',
        highlight: 'Dura-Ace Di2',
        accentColorValue: 0xFFF97316,
        tags: ['主推', '竞赛', '高端'],
        savedAtLabel: '昨天 21:30',
      ),
      GarageBuild(
        id: 'garage-02',
        title: 'Dogma F · 科技版',
        subtitle: '冰川银蓝 / Bora Ultra WTO',
        priceLabel: '¥62799',
        weightLabel: '7010 g',
        highlight: 'SRAM Red AXS',
        accentColorValue: 0xFF2563EB,
        tags: ['科技', '展示', '海报'],
        savedAtLabel: '03-27 14:20',
      ),
    ];
  }

  @override
  Future<List<OrderSummary>> fetchOrders() async {
    await Future<void>.delayed(const Duration(milliseconds: 220));
    return const [
      OrderSummary(
        id: 'RS24032901',
        title: 'SL8 定制方案订单',
        status: '已支付，待装配',
        detail: '管理员已接收配置方案，正在准备轮组与把组装配。',
        progress: 0.42,
        accentColorValue: 0xFFF97316,
        nextAction: '预计 3 天内进入发货阶段',
      ),
      OrderSummary(
        id: 'RS24032207',
        title: '品牌联名壁纸包',
        status: '已完成',
        detail: '壁纸素材与定制海报已生成，可在车库中查看。',
        progress: 1.0,
        accentColorValue: 0xFF22C55E,
        nextAction: '支持再次导出或分享到社交平台',
      ),
    ];
  }

  @override
  Future<ProfileSnapshot> fetchProfile() async {
    await Future<void>.delayed(const Duration(milliseconds: 180));
    return const ProfileSnapshot(
      displayName: 'Max / 首版演示账号',
      tierName: 'Pro Builder',
      memberCode: 'RS-2026-ALPHA',
      uploadQuota: '8 / 月',
      exportQuota: '20 / 月',
      savedBuildCount: '2 个',
      focus: '首版重点：配置器、车库、订单、涂装入口',
    );
  }
}

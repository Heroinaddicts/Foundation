class HeroBannerModel {
  const HeroBannerModel({
    required this.id,
    required this.eyebrow,
    required this.title,
    required this.subtitle,
    required this.cta,
    required this.startColorValue,
    required this.endColorValue,
  });

  factory HeroBannerModel.fromJson(Map<String, dynamic> json) {
    return HeroBannerModel(
      id: _stringValue(json['id']),
      eyebrow: _stringValue(json['eyebrow']),
      title: _stringValue(json['title']),
      subtitle: _stringValue(json['subtitle']),
      cta: _stringValue(json['cta']),
      startColorValue: _intValue(json['startColorValue']),
      endColorValue: _intValue(json['endColorValue']),
    );
  }

  final String id;
  final String eyebrow;
  final String title;
  final String subtitle;
  final String cta;
  final int startColorValue;
  final int endColorValue;
}

class FeaturedBike {
  const FeaturedBike({
    required this.id,
    required this.brand,
    required this.model,
    required this.tag,
    required this.story,
    required this.priceLabel,
    required this.primaryColorValue,
    required this.accentColorValue,
  });

  factory FeaturedBike.fromJson(Map<String, dynamic> json) {
    return FeaturedBike(
      id: _stringValue(json['id']),
      brand: _stringValue(json['brand']),
      model: _stringValue(json['model']),
      tag: _stringValue(json['tag']),
      story: _stringValue(json['story']),
      priceLabel: _stringValue(json['priceLabel']),
      primaryColorValue: _intValue(json['primaryColorValue']),
      accentColorValue: _intValue(json['accentColorValue']),
    );
  }

  final String id;
  final String brand;
  final String model;
  final String tag;
  final String story;
  final String priceLabel;
  final int primaryColorValue;
  final int accentColorValue;
}

class HomeFeed {
  const HomeFeed({
    required this.banners,
    required this.featuredBikes,
    required this.highlightMetrics,
  });

  factory HomeFeed.fromJson(Map<String, dynamic> json) {
    return HomeFeed(
      banners: _listOfMap(
        json['banners'],
      ).map(HeroBannerModel.fromJson).toList(),
      featuredBikes: _listOfMap(
        json['featured_bikes'],
      ).map(FeaturedBike.fromJson).toList(),
      highlightMetrics: _listOfDynamic(
        json['highlight_metrics'],
      ).map(_stringValue).toList(),
    );
  }

  final List<HeroBannerModel> banners;
  final List<FeaturedBike> featuredBikes;
  final List<String> highlightMetrics;
}

class AccessoryCategory {
  const AccessoryCategory({
    required this.id,
    required this.label,
    required this.shortLabel,
    required this.caption,
  });

  factory AccessoryCategory.fromJson(Map<String, dynamic> json) {
    return AccessoryCategory(
      id: _stringValue(json['id']),
      label: _stringValue(json['label']),
      shortLabel: _stringValue(json['shortLabel']),
      caption: _stringValue(json['caption']),
    );
  }

  final String id;
  final String label;
  final String shortLabel;
  final String caption;
}

class AccessoryOption {
  const AccessoryOption({
    required this.id,
    required this.categoryId,
    required this.title,
    required this.subtitle,
    required this.description,
    required this.tag,
    required this.priceDelta,
    required this.weightDelta,
    required this.primaryColorValue,
    required this.accentColorValue,
  });

  factory AccessoryOption.fromJson(Map<String, dynamic> json) {
    return AccessoryOption(
      id: _stringValue(json['id']),
      categoryId: _stringValue(json['categoryId']),
      title: _stringValue(json['title']),
      subtitle: _stringValue(json['subtitle']),
      description: _stringValue(json['description']),
      tag: _stringValue(json['tag']),
      priceDelta: _intValue(json['priceDelta']),
      weightDelta: _intValue(json['weightDelta']),
      primaryColorValue: _intValue(json['primaryColorValue']),
      accentColorValue: _intValue(json['accentColorValue']),
    );
  }

  final String id;
  final String categoryId;
  final String title;
  final String subtitle;
  final String description;
  final String tag;
  final int priceDelta;
  final int weightDelta;
  final int primaryColorValue;
  final int accentColorValue;
}

class ConfiguratorBootstrap {
  const ConfiguratorBootstrap({
    required this.baseModelName,
    required this.baseSubtitle,
    required this.basePrice,
    required this.baseWeight,
    required this.categories,
    required this.optionsByCategory,
  });

  factory ConfiguratorBootstrap.fromJson(Map<String, dynamic> json) {
    final optionsByCategory = <String, List<AccessoryOption>>{};
    final rawOptions =
        (json['options_by_category'] as Map?) ?? <String, dynamic>{};

    for (final entry in rawOptions.entries) {
      optionsByCategory[entry.key.toString()] = _listOfMap(
        entry.value,
      ).map(AccessoryOption.fromJson).toList();
    }

    return ConfiguratorBootstrap(
      baseModelName: _stringValue(json['base_model_name']),
      baseSubtitle: _stringValue(json['base_subtitle']),
      basePrice: _intValue(json['base_price']),
      baseWeight: _intValue(json['base_weight']),
      categories: _listOfMap(
        json['categories'],
      ).map(AccessoryCategory.fromJson).toList(),
      optionsByCategory: optionsByCategory,
    );
  }

  final String baseModelName;
  final String baseSubtitle;
  final int basePrice;
  final int baseWeight;
  final List<AccessoryCategory> categories;
  final Map<String, List<AccessoryOption>> optionsByCategory;

  BuildDraft createInitialDraft() {
    final selections = <String, AccessoryOption>{};
    for (final category in categories) {
      final options = optionsByCategory[category.id];
      if (options != null && options.isNotEmpty) {
        selections[category.id] = options.first;
      }
    }
    return BuildDraft(selections: selections);
  }
}

class BuildDraft {
  const BuildDraft({required this.selections});

  final Map<String, AccessoryOption> selections;

  AccessoryOption? optionFor(String categoryId) => selections[categoryId];

  BuildDraft copyWithSelection(String categoryId, AccessoryOption option) {
    final next = Map<String, AccessoryOption>.from(selections);
    next[categoryId] = option;
    return BuildDraft(selections: next);
  }

  int totalPrice(int basePrice) {
    return basePrice +
        selections.values.fold<int>(
          0,
          (sum, option) => sum + option.priceDelta,
        );
  }

  int totalWeight(int baseWeight) {
    return baseWeight +
        selections.values.fold<int>(
          0,
          (sum, option) => sum + option.weightDelta,
        );
  }

  int get primaryColorValue {
    return optionFor('paint')?.primaryColorValue ??
        optionFor('frame')?.primaryColorValue ??
        0xFF202A44;
  }

  int get accentColorValue {
    return optionFor('wheelset')?.accentColorValue ??
        optionFor('paint')?.accentColorValue ??
        0xFFF56E2A;
  }

  List<String> buildHighlights() {
    final frame = optionFor('frame')?.title;
    final groupset = optionFor('groupset')?.title;
    final paint = optionFor('paint')?.title;
    return [?frame, ?groupset, ?paint];
  }

  GarageBuild toGarageBuild({
    required ConfiguratorBootstrap bootstrap,
    required int sequence,
  }) {
    final frame = optionFor('frame')?.title ?? bootstrap.baseModelName;
    final paint = optionFor('paint')?.title ?? '默认涂装';
    final wheelset = optionFor('wheelset')?.title ?? '标准轮组';

    return GarageBuild(
      id: 'garage-$sequence',
      title: '$frame · 方案 ${sequence.toString().padLeft(2, '0')}',
      subtitle: '$paint / $wheelset',
      priceLabel: '¥${totalPrice(bootstrap.basePrice)}',
      weightLabel: '${totalWeight(bootstrap.baseWeight)} g',
      highlight: optionFor('groupset')?.title ?? '公路竞赛套件',
      accentColorValue: accentColorValue,
      tags: buildHighlights(),
      savedAtLabel: '刚刚保存',
    );
  }
}

class GarageBuild {
  const GarageBuild({
    required this.id,
    required this.title,
    required this.subtitle,
    required this.priceLabel,
    required this.weightLabel,
    required this.highlight,
    required this.accentColorValue,
    required this.tags,
    required this.savedAtLabel,
  });

  factory GarageBuild.fromJson(Map<String, dynamic> json) {
    return GarageBuild(
      id: _stringValue(json['id']),
      title: _stringValue(json['title']),
      subtitle: _stringValue(json['subtitle']),
      priceLabel: _stringValue(json['priceLabel']),
      weightLabel: _stringValue(json['weightLabel']),
      highlight: _stringValue(json['highlight']),
      accentColorValue: _intValue(json['accentColorValue']),
      tags: _listOfDynamic(json['tags']).map(_stringValue).toList(),
      savedAtLabel: _stringValue(json['savedAtLabel']),
    );
  }

  final String id;
  final String title;
  final String subtitle;
  final String priceLabel;
  final String weightLabel;
  final String highlight;
  final int accentColorValue;
  final List<String> tags;
  final String savedAtLabel;
}

class OrderSummary {
  const OrderSummary({
    required this.id,
    required this.title,
    required this.status,
    required this.detail,
    required this.progress,
    required this.accentColorValue,
    required this.nextAction,
  });

  factory OrderSummary.fromJson(Map<String, dynamic> json) {
    return OrderSummary(
      id: _stringValue(json['id']),
      title: _stringValue(json['title']),
      status: _stringValue(json['status']),
      detail: _stringValue(json['detail']),
      progress: _doubleValue(json['progress']),
      accentColorValue: _intValue(json['accentColorValue']),
      nextAction: _stringValue(json['nextAction']),
    );
  }

  final String id;
  final String title;
  final String status;
  final String detail;
  final double progress;
  final int accentColorValue;
  final String nextAction;
}

class ProfileSnapshot {
  const ProfileSnapshot({
    required this.displayName,
    required this.tierName,
    required this.memberCode,
    required this.uploadQuota,
    required this.exportQuota,
    required this.savedBuildCount,
    required this.focus,
  });

  factory ProfileSnapshot.fromJson(Map<String, dynamic> json) {
    return ProfileSnapshot(
      displayName: _stringValue(json['display_name']),
      tierName: _stringValue(json['tier_name']),
      memberCode: _stringValue(json['member_code']),
      uploadQuota: _stringValue(json['upload_quota']),
      exportQuota: _stringValue(json['export_quota']),
      savedBuildCount: _stringValue(json['saved_build_count']),
      focus: _stringValue(json['focus']),
    );
  }

  final String displayName;
  final String tierName;
  final String memberCode;
  final String uploadQuota;
  final String exportQuota;
  final String savedBuildCount;
  final String focus;
}

String _stringValue(dynamic value) => value?.toString() ?? '';

int _intValue(dynamic value) {
  if (value is int) {
    return value;
  }
  if (value is num) {
    return value.toInt();
  }
  return int.tryParse(value?.toString() ?? '') ?? 0;
}

double _doubleValue(dynamic value) {
  if (value is double) {
    return value;
  }
  if (value is num) {
    return value.toDouble();
  }
  return double.tryParse(value?.toString() ?? '') ?? 0;
}

List<dynamic> _listOfDynamic(dynamic value) {
  if (value is List) {
    return value;
  }
  return const [];
}

List<Map<String, dynamic>> _listOfMap(dynamic value) {
  return _listOfDynamic(
    value,
  ).whereType<Map>().map((item) => Map<String, dynamic>.from(item)).toList();
}

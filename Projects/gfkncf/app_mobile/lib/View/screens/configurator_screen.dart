import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Services/Interface/configurator_service_interface.dart';
import 'package:app_mobile/View/widgets/bike_illustration.dart';
import 'package:flutter/material.dart';

class ConfiguratorScreen extends StatefulWidget {
  const ConfiguratorScreen({
    super.key,
    required this.service,
    required this.onSaveBuild,
  });

  final ConfiguratorServiceInterface service;
  final void Function(ConfiguratorBootstrap bootstrap, BuildDraft draft)
  onSaveBuild;

  @override
  State<ConfiguratorScreen> createState() => _ConfiguratorScreenState();
}

class _ConfiguratorScreenState extends State<ConfiguratorScreen> {
  late Future<ConfiguratorBootstrap> _future;
  BuildDraft? _draft;
  String? _activeCategoryId;

  @override
  void initState() {
    super.initState();
    _future = _loadBootstrap();
  }

  Future<ConfiguratorBootstrap> _loadBootstrap() async {
    final bootstrap = await widget.service.loadConfigurator();
    _draft ??= bootstrap.createInitialDraft();
    _activeCategoryId ??= bootstrap.categories.first.id;
    return bootstrap;
  }

  void _selectCategory(String categoryId) {
    setState(() {
      _activeCategoryId = categoryId;
    });
  }

  void _selectOption(String categoryId, AccessoryOption option) {
    setState(() {
      _draft = widget.service.selectOption(
        currentDraft: _draft!,
        categoryId: categoryId,
        option: option,
      );
    });
  }

  @override
  Widget build(BuildContext context) {
    return FutureBuilder<ConfiguratorBootstrap>(
      future: _future,
      builder: (context, snapshot) {
        if (snapshot.connectionState != ConnectionState.done) {
          return const Center(child: CircularProgressIndicator());
        }

        if (snapshot.hasError || !snapshot.hasData || _draft == null) {
          return Center(
            child: FilledButton(
              onPressed: () {
                setState(() {
                  _future = _loadBootstrap();
                });
              },
              child: const Text('重新加载配置器'),
            ),
          );
        }

        final bootstrap = snapshot.data!;
        final draft = _draft!;
        final activeCategory = bootstrap.categories.firstWhere(
          (category) => category.id == _activeCategoryId,
          orElse: () => bootstrap.categories.first,
        );
        final options =
            bootstrap.optionsByCategory[activeCategory.id] ??
            <AccessoryOption>[];

        return ListView(
          padding: const EdgeInsets.fromLTRB(20, 12, 20, 140),
          children: [
            Row(
              children: [
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Container(
                        padding: const EdgeInsets.symmetric(
                          horizontal: 12,
                          vertical: 7,
                        ),
                        decoration: BoxDecoration(
                          color: Colors.white.withValues(alpha: 0.9),
                          borderRadius: BorderRadius.circular(999),
                        ),
                        child: const Text(
                          '配置器首版',
                          style: TextStyle(
                            fontSize: 12,
                            fontWeight: FontWeight.w700,
                          ),
                        ),
                      ),
                      const SizedBox(height: 14),
                      Text(
                        '先把主流程跑通。',
                        style: Theme.of(context).textTheme.displayMedium,
                      ),
                      const SizedBox(height: 8),
                      Text(
                        bootstrap.baseSubtitle,
                        style: Theme.of(context).textTheme.bodyLarge,
                      ),
                    ],
                  ),
                ),
              ],
            ),
            const SizedBox(height: 24),
            BikeIllustration(
              primaryColor: Color(draft.primaryColorValue),
              accentColor: Color(draft.accentColorValue),
              title: bootstrap.baseModelName,
              subtitle:
                  '${_selectedTitle(draft, 'frame')} · ${_selectedTitle(draft, 'paint')}',
              tags: draft.buildHighlights(),
              height: 280,
            ),
            const SizedBox(height: 18),
            Row(
              children: [
                Expanded(
                  child: _MetricTile(
                    label: '整车价格',
                    value: '¥${draft.totalPrice(bootstrap.basePrice)}',
                    caption: '含当前已选配件',
                  ),
                ),
                const SizedBox(width: 12),
                Expanded(
                  child: _MetricTile(
                    label: '预估重量',
                    value: '${draft.totalWeight(bootstrap.baseWeight)} g',
                    caption: '仅作首版演示',
                  ),
                ),
              ],
            ),
            const SizedBox(height: 24),
            Text('选择模块', style: Theme.of(context).textTheme.headlineMedium),
            const SizedBox(height: 12),
            SingleChildScrollView(
              scrollDirection: Axis.horizontal,
              child: Row(
                children: bootstrap.categories
                    .map(
                      (category) => Padding(
                        padding: const EdgeInsets.only(right: 10),
                        child: ChoiceChip(
                          label: Text(category.shortLabel),
                          selected: category.id == activeCategory.id,
                          onSelected: (_) => _selectCategory(category.id),
                        ),
                      ),
                    )
                    .toList(),
              ),
            ),
            const SizedBox(height: 18),
            Card(
              child: Padding(
                padding: const EdgeInsets.all(18),
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text(
                      activeCategory.label,
                      style: Theme.of(context).textTheme.titleLarge,
                    ),
                    const SizedBox(height: 6),
                    Text(
                      activeCategory.caption,
                      style: Theme.of(context).textTheme.bodyMedium,
                    ),
                  ],
                ),
              ),
            ),
            const SizedBox(height: 14),
            ...options.map((option) {
              final selected =
                  draft.optionFor(activeCategory.id)?.id == option.id;
              return Padding(
                padding: const EdgeInsets.only(bottom: 14),
                child: _OptionCard(
                  option: option,
                  selected: selected,
                  onTap: () => _selectOption(activeCategory.id, option),
                ),
              );
            }),
            const SizedBox(height: 10),
            FilledButton(
              onPressed: () => widget.onSaveBuild(bootstrap, draft),
              child: const Text('保存到车库'),
            ),
          ],
        );
      },
    );
  }

  String _selectedTitle(BuildDraft draft, String categoryId) {
    return draft.optionFor(categoryId)?.title ?? '-';
  }
}

class _MetricTile extends StatelessWidget {
  const _MetricTile({
    required this.label,
    required this.value,
    required this.caption,
  });

  final String label;
  final String value;
  final String caption;

  @override
  Widget build(BuildContext context) {
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(18),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(label, style: Theme.of(context).textTheme.bodyMedium),
            const SizedBox(height: 8),
            Text(
              value,
              style: Theme.of(
                context,
              ).textTheme.headlineMedium?.copyWith(fontSize: 24),
            ),
            const SizedBox(height: 6),
            Text(caption, style: Theme.of(context).textTheme.bodyMedium),
          ],
        ),
      ),
    );
  }
}

class _OptionCard extends StatelessWidget {
  const _OptionCard({
    required this.option,
    required this.selected,
    required this.onTap,
  });

  final AccessoryOption option;
  final bool selected;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    return AnimatedContainer(
      duration: const Duration(milliseconds: 180),
      decoration: BoxDecoration(
        color: selected ? const Color(0xFF111827) : Colors.white,
        borderRadius: BorderRadius.circular(24),
        border: Border.all(
          color: selected
              ? Colors.transparent
              : Colors.black.withValues(alpha: 0.08),
        ),
      ),
      child: Material(
        color: Colors.transparent,
        child: InkWell(
          onTap: onTap,
          borderRadius: BorderRadius.circular(24),
          child: Padding(
            padding: const EdgeInsets.all(18),
            child: Row(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Container(
                  width: 52,
                  height: 52,
                  decoration: BoxDecoration(
                    borderRadius: BorderRadius.circular(16),
                    gradient: LinearGradient(
                      colors: [
                        Color(option.primaryColorValue),
                        Color(option.accentColorValue),
                      ],
                    ),
                  ),
                ),
                const SizedBox(width: 14),
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        option.title,
                        style: Theme.of(context).textTheme.titleLarge?.copyWith(
                          color: selected ? Colors.white : null,
                        ),
                      ),
                      const SizedBox(height: 6),
                      Text(
                        '${option.subtitle} · ${option.tag}',
                        style: Theme.of(context).textTheme.bodyMedium?.copyWith(
                          color: selected
                              ? Colors.white.withValues(alpha: 0.78)
                              : null,
                        ),
                      ),
                      const SizedBox(height: 8),
                      Text(
                        option.description,
                        style: Theme.of(context).textTheme.bodyMedium?.copyWith(
                          color: selected
                              ? Colors.white.withValues(alpha: 0.72)
                              : null,
                        ),
                      ),
                    ],
                  ),
                ),
                const SizedBox(width: 12),
                Column(
                  crossAxisAlignment: CrossAxisAlignment.end,
                  children: [
                    Text(
                      option.priceDelta == 0
                          ? '标配'
                          : '${option.priceDelta > 0 ? '+' : ''}${option.priceDelta}',
                      style: Theme.of(context).textTheme.titleLarge?.copyWith(
                        color: selected ? Colors.white : null,
                      ),
                    ),
                    const SizedBox(height: 6),
                    Text(
                      '${option.weightDelta > 0 ? '+' : ''}${option.weightDelta} g',
                      style: Theme.of(context).textTheme.bodyMedium?.copyWith(
                        color: selected
                            ? Colors.white.withValues(alpha: 0.78)
                            : null,
                      ),
                    ),
                  ],
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

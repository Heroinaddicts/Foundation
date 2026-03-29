import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Services/Interface/garage_service_interface.dart';
import 'package:flutter/material.dart';

class GarageScreen extends StatefulWidget {
  const GarageScreen({
    super.key,
    required this.service,
    required this.refreshToken,
    required this.onCreateBuild,
  });

  final GarageServiceInterface service;
  final int refreshToken;
  final VoidCallback onCreateBuild;

  @override
  State<GarageScreen> createState() => _GarageScreenState();
}

class _GarageScreenState extends State<GarageScreen> {
  late Future<List<GarageBuild>> _future;

  @override
  void initState() {
    super.initState();
    _future = widget.service.loadGarageBuilds();
  }

  @override
  void didUpdateWidget(covariant GarageScreen oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.refreshToken != widget.refreshToken) {
      _future = widget.service.loadGarageBuilds();
    }
  }

  @override
  Widget build(BuildContext context) {
    return FutureBuilder<List<GarageBuild>>(
      future: _future,
      builder: (context, snapshot) {
        if (snapshot.connectionState != ConnectionState.done) {
          return const Center(child: CircularProgressIndicator());
        }

        if (snapshot.hasError || !snapshot.hasData) {
          return Center(
            child: FilledButton(
              onPressed: () {
                setState(() {
                  _future = widget.service.loadGarageBuilds();
                });
              },
              child: const Text('重新加载车库'),
            ),
          );
        }

        final builds = snapshot.data!;

        return ListView(
          padding: const EdgeInsets.fromLTRB(20, 12, 20, 140),
          children: [
            Text('车库', style: Theme.of(context).textTheme.displayMedium),
            const SizedBox(height: 8),
            Text(
              '这里展示用户保存过的整车方案。首版先支持查看方案摘要和快速回到配置器。',
              style: Theme.of(context).textTheme.bodyLarge,
            ),
            const SizedBox(height: 22),
            Row(
              children: [
                Expanded(
                  child: _GarageMetric(
                    label: '已保存方案',
                    value: '${builds.length}',
                    caption: '包含本地新增方案',
                  ),
                ),
                const SizedBox(width: 12),
                Expanded(
                  child: _GarageMetric(
                    label: '本地新增',
                    value: '${widget.service.localBuildCount}',
                    caption: widget.service.localBuildCount == 0
                        ? '尚未新增方案'
                        : '已写入业务层缓存',
                  ),
                ),
              ],
            ),
            const SizedBox(height: 18),
            OutlinedButton(
              onPressed: widget.onCreateBuild,
              child: const Text('去配置新的整车方案'),
            ),
            const SizedBox(height: 18),
            ...builds.map(
              (buildItem) => Padding(
                padding: const EdgeInsets.only(bottom: 14),
                child: _GarageBuildCard(buildItem: buildItem),
              ),
            ),
          ],
        );
      },
    );
  }
}

class _GarageMetric extends StatelessWidget {
  const _GarageMetric({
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
            Text(value, style: Theme.of(context).textTheme.headlineMedium),
            const SizedBox(height: 6),
            Text(caption, style: Theme.of(context).textTheme.bodyMedium),
          ],
        ),
      ),
    );
  }
}

class _GarageBuildCard extends StatelessWidget {
  const _GarageBuildCard({required this.buildItem});

  final GarageBuild buildItem;

  @override
  Widget build(BuildContext context) {
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(18),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(
              children: [
                Container(
                  width: 52,
                  height: 52,
                  decoration: BoxDecoration(
                    color: Color(
                      buildItem.accentColorValue,
                    ).withValues(alpha: 0.12),
                    borderRadius: BorderRadius.circular(18),
                  ),
                  child: Icon(
                    Icons.directions_bike_rounded,
                    color: Color(buildItem.accentColorValue),
                  ),
                ),
                const SizedBox(width: 14),
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        buildItem.title,
                        style: Theme.of(context).textTheme.titleLarge,
                      ),
                      const SizedBox(height: 4),
                      Text(
                        buildItem.subtitle,
                        style: Theme.of(context).textTheme.bodyMedium,
                      ),
                    ],
                  ),
                ),
              ],
            ),
            const SizedBox(height: 16),
            Wrap(
              spacing: 8,
              runSpacing: 8,
              children: buildItem.tags
                  .map((tag) => Chip(label: Text(tag)))
                  .toList(),
            ),
            const SizedBox(height: 14),
            Row(
              children: [
                Expanded(
                  child: _InlineInfo(label: '价格', value: buildItem.priceLabel),
                ),
                Expanded(
                  child: _InlineInfo(label: '重量', value: buildItem.weightLabel),
                ),
                Expanded(
                  child: _InlineInfo(label: '重点', value: buildItem.highlight),
                ),
              ],
            ),
            const SizedBox(height: 14),
            Text(
              '保存时间：${buildItem.savedAtLabel}',
              style: Theme.of(context).textTheme.bodyMedium,
            ),
          ],
        ),
      ),
    );
  }
}

class _InlineInfo extends StatelessWidget {
  const _InlineInfo({required this.label, required this.value});

  final String label;
  final String value;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(label, style: Theme.of(context).textTheme.bodyMedium),
        const SizedBox(height: 6),
        Text(
          value,
          style: Theme.of(
            context,
          ).textTheme.titleMedium?.copyWith(fontWeight: FontWeight.w700),
        ),
      ],
    );
  }
}

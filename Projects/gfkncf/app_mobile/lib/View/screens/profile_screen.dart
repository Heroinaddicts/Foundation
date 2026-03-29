import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Services/Interface/profile_service_interface.dart';
import 'package:flutter/material.dart';

class ProfileScreen extends StatefulWidget {
  const ProfileScreen({super.key, required this.service});

  final ProfileServiceInterface service;

  @override
  State<ProfileScreen> createState() => _ProfileScreenState();
}

class _ProfileScreenState extends State<ProfileScreen> {
  late Future<ProfileSnapshot> _future;

  @override
  void initState() {
    super.initState();
    _future = widget.service.loadProfile();
  }

  @override
  Widget build(BuildContext context) {
    return FutureBuilder<ProfileSnapshot>(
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
                  _future = widget.service.loadProfile();
                });
              },
              child: const Text('重新加载个人中心'),
            ),
          );
        }

        final profile = snapshot.data!;
        return ListView(
          padding: const EdgeInsets.fromLTRB(20, 12, 20, 140),
          children: [
            Text('我的', style: Theme.of(context).textTheme.displayMedium),
            const SizedBox(height: 8),
            Text(
              '首版先展示会员档位、配额和后续要接的功能入口。',
              style: Theme.of(context).textTheme.bodyLarge,
            ),
            const SizedBox(height: 22),
            Container(
              padding: const EdgeInsets.all(22),
              decoration: BoxDecoration(
                gradient: const LinearGradient(
                  begin: Alignment.topLeft,
                  end: Alignment.bottomRight,
                  colors: [
                    Color(0xFF0F172A),
                    Color(0xFF1E293B),
                    Color(0xFF312E81),
                  ],
                ),
                borderRadius: BorderRadius.circular(30),
              ),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(
                    profile.displayName,
                    style: Theme.of(
                      context,
                    ).textTheme.headlineMedium?.copyWith(color: Colors.white),
                  ),
                  const SizedBox(height: 8),
                  Text(
                    '${profile.tierName} · ${profile.memberCode}',
                    style: Theme.of(context).textTheme.bodyMedium?.copyWith(
                      color: Colors.white.withValues(alpha: 0.78),
                    ),
                  ),
                  const SizedBox(height: 18),
                  Text(
                    profile.focus,
                    style: Theme.of(context).textTheme.bodyLarge?.copyWith(
                      color: Colors.white.withValues(alpha: 0.84),
                    ),
                  ),
                ],
              ),
            ),
            const SizedBox(height: 18),
            Row(
              children: [
                Expanded(
                  child: _ProfileMetric(
                    label: '上传配额',
                    value: profile.uploadQuota,
                  ),
                ),
                const SizedBox(width: 12),
                Expanded(
                  child: _ProfileMetric(
                    label: '导出配额',
                    value: profile.exportQuota,
                  ),
                ),
              ],
            ),
            const SizedBox(height: 12),
            _ProfileMetric(label: '已保存方案', value: profile.savedBuildCount),
            const SizedBox(height: 18),
            Text('后续入口预留', style: Theme.of(context).textTheme.headlineMedium),
            const SizedBox(height: 12),
            const _ProfileEntry(
              icon: Icons.palette_outlined,
              title: '涂装工坊',
              subtitle: '后续接颜色、材质和模板规则',
            ),
            const SizedBox(height: 12),
            const _ProfileEntry(
              icon: Icons.wallpaper_outlined,
              title: '壁纸导出',
              subtitle: '后续接壁纸模板、高清导出和分享',
            ),
            const SizedBox(height: 12),
            const _ProfileEntry(
              icon: Icons.support_agent_outlined,
              title: '上传请求',
              subtitle: '后续接用户上传整车需求和后台流转',
            ),
          ],
        );
      },
    );
  }
}

class _ProfileMetric extends StatelessWidget {
  const _ProfileMetric({required this.label, required this.value});

  final String label;
  final String value;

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
              ).textTheme.titleLarge?.copyWith(fontWeight: FontWeight.w800),
            ),
          ],
        ),
      ),
    );
  }
}

class _ProfileEntry extends StatelessWidget {
  const _ProfileEntry({
    required this.icon,
    required this.title,
    required this.subtitle,
  });

  final IconData icon;
  final String title;
  final String subtitle;

  @override
  Widget build(BuildContext context) {
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(18),
        child: Row(
          children: [
            Container(
              width: 48,
              height: 48,
              decoration: BoxDecoration(
                color: const Color(0xFFF4EFE6),
                borderRadius: BorderRadius.circular(16),
              ),
              child: Icon(icon),
            ),
            const SizedBox(width: 14),
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(title, style: Theme.of(context).textTheme.titleLarge),
                  const SizedBox(height: 4),
                  Text(subtitle, style: Theme.of(context).textTheme.bodyMedium),
                ],
              ),
            ),
            const Icon(Icons.chevron_right_rounded),
          ],
        ),
      ),
    );
  }
}

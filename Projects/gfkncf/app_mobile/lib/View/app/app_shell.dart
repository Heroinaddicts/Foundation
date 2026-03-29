import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Services/service_bundle.dart';
import 'package:app_mobile/View/screens/configurator_screen.dart';
import 'package:app_mobile/View/screens/garage_screen.dart';
import 'package:app_mobile/View/screens/home_screen.dart';
import 'package:app_mobile/View/screens/orders_screen.dart';
import 'package:app_mobile/View/screens/profile_screen.dart';
import 'package:flutter/material.dart';

class AppShell extends StatefulWidget {
  const AppShell({super.key, required this.services});

  final RideSpecServiceBundle services;

  @override
  State<AppShell> createState() => _AppShellState();
}

class _AppShellState extends State<AppShell> {
  int _currentIndex = 0;
  int _garageRefreshToken = 0;

  void _goTo(int index) {
    setState(() {
      _currentIndex = index;
    });
  }

  void _handleSaveBuild(ConfiguratorBootstrap bootstrap, BuildDraft draft) {
    final build = widget.services.garageService.saveBuild(
      bootstrap: bootstrap,
      draft: draft,
    );

    setState(() {
      _garageRefreshToken += 1;
      _currentIndex = 2;
    });

    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Text('已保存到车库：${build.title}'),
        behavior: SnackBarBehavior.floating,
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final screens = <Widget>[
      HomeScreen(
        service: widget.services.homeService,
        onStartBuild: () => _goTo(1),
      ),
      ConfiguratorScreen(
        service: widget.services.configuratorService,
        onSaveBuild: _handleSaveBuild,
      ),
      GarageScreen(
        service: widget.services.garageService,
        refreshToken: _garageRefreshToken,
        onCreateBuild: () => _goTo(1),
      ),
      OrdersScreen(service: widget.services.ordersService),
      ProfileScreen(service: widget.services.profileService),
    ];

    return Scaffold(
      extendBody: true,
      body: Container(
        decoration: const BoxDecoration(
          gradient: LinearGradient(
            begin: Alignment.topCenter,
            end: Alignment.bottomCenter,
            colors: [Color(0xFFFBF7F1), Color(0xFFF4EFE6)],
          ),
        ),
        child: SafeArea(
          bottom: false,
          child: IndexedStack(index: _currentIndex, children: screens),
        ),
      ),
      bottomNavigationBar: SafeArea(
        top: false,
        child: Padding(
          padding: const EdgeInsets.fromLTRB(16, 8, 16, 12),
          child: ClipRRect(
            borderRadius: BorderRadius.circular(28),
            child: NavigationBar(
              selectedIndex: _currentIndex,
              onDestinationSelected: _goTo,
              destinations: const [
                NavigationDestination(
                  icon: Icon(Icons.home_outlined),
                  selectedIcon: Icon(Icons.home_rounded),
                  label: '首页',
                ),
                NavigationDestination(
                  icon: Icon(Icons.tune_outlined),
                  selectedIcon: Icon(Icons.tune_rounded),
                  label: '配置器',
                ),
                NavigationDestination(
                  icon: Icon(Icons.directions_bike_outlined),
                  selectedIcon: Icon(Icons.directions_bike_rounded),
                  label: '车库',
                ),
                NavigationDestination(
                  icon: Icon(Icons.receipt_long_outlined),
                  selectedIcon: Icon(Icons.receipt_long_rounded),
                  label: '订单',
                ),
                NavigationDestination(
                  icon: Icon(Icons.person_outline_rounded),
                  selectedIcon: Icon(Icons.person_rounded),
                  label: '我的',
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

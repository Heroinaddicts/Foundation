import 'package:app_mobile/Services/service_bundle.dart';
import 'package:app_mobile/View/app/app_shell.dart';
import 'package:app_mobile/View/theme/app_theme.dart';
import 'package:flutter/material.dart';

class RideSpecApp extends StatelessWidget {
  const RideSpecApp({super.key, this.services});

  final RideSpecServiceBundle? services;

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      debugShowCheckedModeBanner: false,
      title: 'RideSpec',
      theme: AppTheme.build(),
      home: AppShell(services: services ?? RideSpecServiceBundle.live()),
    );
  }
}

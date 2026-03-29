import 'package:app_mobile/Core/Api/app_models.dart';

abstract class GarageServiceInterface {
  Future<List<GarageBuild>> loadGarageBuilds();
  GarageBuild saveBuild({
    required ConfiguratorBootstrap bootstrap,
    required BuildDraft draft,
  });
  int get localBuildCount;
}

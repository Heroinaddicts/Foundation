import 'package:app_mobile/Core/Api/app_models.dart';

abstract class ConfiguratorServiceInterface {
  Future<ConfiguratorBootstrap> loadConfigurator();
  BuildDraft selectOption({
    required BuildDraft currentDraft,
    required String categoryId,
    required AccessoryOption option,
  });
}

import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Core/Api/ridespec_api_interface.dart';
import 'package:app_mobile/Services/Interface/configurator_service_interface.dart';

class ConfiguratorService implements ConfiguratorServiceInterface {
  ConfiguratorService({required RideSpecApiInterface api}) : _api = api;

  final RideSpecApiInterface _api;

  @override
  Future<ConfiguratorBootstrap> loadConfigurator() => _api.fetchConfigurator();

  @override
  BuildDraft selectOption({
    required BuildDraft currentDraft,
    required String categoryId,
    required AccessoryOption option,
  }) {
    return currentDraft.copyWithSelection(categoryId, option);
  }
}

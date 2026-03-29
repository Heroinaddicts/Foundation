import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Core/Api/ridespec_api_interface.dart';
import 'package:app_mobile/Services/Interface/profile_service_interface.dart';

class ProfileService implements ProfileServiceInterface {
  ProfileService({required RideSpecApiInterface api}) : _api = api;

  final RideSpecApiInterface _api;

  @override
  Future<ProfileSnapshot> loadProfile() => _api.fetchProfile();
}

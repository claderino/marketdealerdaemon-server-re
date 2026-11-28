-- ===========================================================
-- Title		:	usp_ReservePurchase
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	±¸¸Å µî·Ï ¿¹¾à
-- ===========================================================
CREATE PROCEDURE dbo.usp_ReservePurchase
(
	@SaleID					BIGINT,
	@PurchaserWID			SMALLINT,
	@PurchaserPCID			BIGINT,
	@PurchaserAccountID		UNIQUEIDENTIFIER,
	@PurchaserWorldName		NVARCHAR(32),
	@PurchaserName			NVARCHAR(32),
	@PurchasePrice			BIGINT,
	@NewPurchaseID			BIGINT	OUTPUT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SET	@NewPurchaseID = 0;
	
	DECLARE	@INIT_TRANCOUNT			INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS			INT = 0,
			@ERR_FAILURE			INT = 1,
			@ERR_ALREADY_RESERVED	INT = 2;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@SaleID, -1) <= 0
				OR	ISNULL(@PurchaserWID, -1) <= 0
				OR	ISNULL(@PurchaserPCID, -1) <= 0
				OR	@PurchaserAccountID IS NULL
				OR	ISNULL(@PurchaserWorldName, N'') = N''
				OR	ISNULL(@PurchaserName, N'') = N''
				OR	ISNULL(@PurchasePrice, -1) <= 0	)	BEGIN
			DECLARE	@gameAccountIdStr	NCHAR(36) = CAST(@PurchaserAccountID AS NCHAR(36));
			RAISERROR(N'invalid parameter, saleId:0x%I64X, purchaserWid:%d, purchaserPcId:0x%I64X, purchaserAccountId:%s, purchaserWorldName:%s, purchaserName:%s, purchasePrice:%I64d', 16, @ERR_FAILURE,
											@SaleID, @PurchaserWID, @PurchaserPCID, @gameAccountIdStr, @PurchaserWorldName, @PurchaserName, @PurchasePrice);
		END
		
		IF	EXISTS	(
						SELECT	1
						FROM	dbo.Purchase
						WHERE	SaleID			= @SaleID
						AND		PurchaserPCID	= @PurchaserPCID
						AND		PurchaseStatus	= 1		-- ¿¹¾à Áß
					)
			RAISERROR(N'already reserved purchase, saleId:0x%I64X, purchaserPcId:0x%I64X', 16, @ERR_ALREADY_RESERVED, @SaleID, @PurchaserPCID);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			DECLARE	@registrationTime	DATETIME = GETDATE();
			
			INSERT INTO dbo.Purchase(
				SaleID,
				PurchaserWID,
				PurchaserPCID,
				PurchaserAccountID,
				PurchaserWorldName,
				PurchaserName,
				PurchasePrice,
				PurchaseStatus,
				RegistrationTime,
				LastStatusUpdateTime
			)
			SELECT	@SaleID,
					@PurchaserWID,
					@PurchaserPCID,
					@PurchaserAccountID,
					@PurchaserWorldName,
					@PurchaserName,
					@PurchasePrice,
					1,	-- ¿¹¾à Áß
					@registrationTime,
					@registrationTime
			FROM	dbo.Sale
			WHERE	SaleID		= @SaleID
			AND		SaleType	= 2		-- Áï½Ã ÆÇ¸Å
			AND		SellerPCID	!= @PurchaserPCID
			AND		SalePrice	= @PurchasePrice
			AND		SaleStatus	= 2;	-- ÆÇ¸Å Áß
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'failed to reserve purchase, saleId:0x%I64X, purchaserPcId:0x%I64X, purchasePrice:%I64d', 16, @ERR_FAILURE, @SaleID, @PurchaserPCID, @PurchasePrice);
			
			SET	@NewPurchaseID = SCOPE_IDENTITY();
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
